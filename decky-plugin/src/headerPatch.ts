// Puts a slot into Steam's own header, next to its status icons.
//
// Technique (the idea comes from MagicPods, github.com/steam3d/MagicPodsDecky; this is an
// independent implementation):
// 1. the header is a memo component exported by Steam's webpack bundle; it is found by
//    strings in its source ("quickAccessHeader", "BShowHeader") and its render function
//    is wrapped with Decky's afterPatch;
// 2. the wrapper inserts the slot into the returned React tree, after the row where SteamOS
//    shows wireless controller batteries (or before the clock);
// 3. headers that were already on screen keep the old function in their React fiber: the
//    fiber is pointed at the wrapper and re-rendered through the header's own state hook.
// Every step fails closed: on any error the header is rendered unchanged.

import { afterPatch, ErrorBoundary, findModuleExport, findSP, getGamepadNavigationTrees, type Patch } from "@decky/ui";
import { cloneElement, createElement, isValidElement, type FC, type ReactElement, type ReactNode } from "react";
import { headerClasses } from "./PadBattery";
import type { IconPosition } from "./settings";

export type Surface = "main" | "qam";

type Fiber = {
  type?: unknown;
  elementType?: unknown;
  return?: Fiber | null;
  alternate?: Fiber | null;
  memoizedState?: { memoizedState?: unknown; queue?: { dispatch?: (action: unknown) => void } } | null;
};

type DeckyWrapped = Function & {
  __deckyOrig?: unknown;
  __deckyPatch?: { hasUnpatched?: boolean; original?: unknown };
};

type HeaderExport = { type: (...args: unknown[]) => ReactNode };

type Anchor = { insert: "before" | "after"; matches: (type: unknown) => boolean };

const LOG = "[BC-250 Pico Bridge]";
const SLOT_KEY = "bc250-pico-bridge-slot";
const CHECK_MS = 2000;
const MAX_TREE_DEPTH = 40;

// ---- reading Steam's minified components -------------------------------------------------

function sourceOf(value: unknown): string {
  let current: unknown = value;
  for (let depth = 0; current && depth < 6; depth += 1) {
    if (typeof current === "function") {
      const original = (current as DeckyWrapped).__deckyOrig;
      if (original && original !== current) {
        current = original;
        continue;
      }
      try {
        return Function.prototype.toString.call(current);
      } catch {
        return "";
      }
    }
    if (typeof current === "object") {
      const wrapper = current as { type?: unknown; render?: unknown };
      current = wrapper.type ?? wrapper.render;
      continue;
    }
    break;
  }
  return "";
}

const kindCache = new WeakMap<object, "row" | "clock" | "other">();

function componentKind(type: unknown): "row" | "clock" | "other" {
  if (!type || (typeof type !== "function" && typeof type !== "object")) return "other";
  const cached = kindCache.get(type as object);
  if (cached) return cached;
  const source = sourceOf(type);
  const kind = source.includes("DesktopBatteryRow")
    ? "row"
    : source.includes(".Clock") && source.includes("DashboardBar")
      ? "clock"
      : "other";
  kindCache.set(type as object, kind);
  return kind;
}

const ANCHORS: Record<IconPosition, Anchor> = {
  controllers: { insert: "after", matches: (type) => componentKind(type) === "row" },
  clock: { insert: "before", matches: (type) => componentKind(type) === "clock" },
};

function isHeaderExport(value: unknown): value is HeaderExport {
  if (!value || typeof value !== "object") return false;
  const inner = (value as { type?: unknown }).type;
  if (typeof inner !== "function") return false;
  const source = sourceOf(inner);
  return source.includes("quickAccessHeader") && source.includes("BShowHeader");
}

// A function left behind by an unpatched Decky wrapper (for example after a plugin reload).
function unwrapStale(value: unknown): unknown {
  let current = value;
  for (let depth = 0; depth < 8 && typeof current === "function"; depth += 1) {
    const patch = (current as DeckyWrapped).__deckyPatch;
    if (!patch?.hasUnpatched || !patch.original || patch.original === current) break;
    current = patch.original;
  }
  return current;
}

// ---- tree insertion ----------------------------------------------------------------------

type InsertResult = { node: ReactNode; found: boolean; inserted: boolean };

function insertSlot(node: ReactNode, slot: ReactElement, anchor: Anchor, depth = 0): InsertResult {
  if (depth > MAX_TREE_DEPTH) return { node, found: false, inserted: false };

  if (Array.isArray(node)) {
    for (let index = 0; index < node.length; index += 1) {
      const result = insertSlot(node[index], slot, anchor, depth + 1);
      if (result.inserted) {
        const copy = [...node];
        copy[index] = result.node;
        return { node: copy, found: true, inserted: true };
      }
      if (result.found) {
        const at = anchor.insert === "before" ? index : index + 1;
        return { node: [...node.slice(0, at), slot, ...node.slice(at)], found: true, inserted: true };
      }
    }
    return { node, found: false, inserted: false };
  }

  if (!isValidElement(node)) return { node, found: false, inserted: false };
  if (anchor.matches(node.type)) return { node, found: true, inserted: false };

  const children = (node.props as { children?: ReactNode }).children;
  if (children === undefined || children === null) return { node, found: false, inserted: false };

  const result = insertSlot(children, slot, anchor, depth + 1);
  if (!result.inserted) return { node, found: result.found, inserted: false };
  return {
    node: cloneElement(node as ReactElement<{ children?: ReactNode }>, { children: result.node }),
    found: true,
    inserted: true,
  };
}

function containsSlot(node: ReactNode, depth = 0): boolean {
  if (depth > MAX_TREE_DEPTH) return false;
  if (Array.isArray(node)) return node.some((child) => containsSlot(child, depth + 1));
  if (!isValidElement(node)) return false;
  if (node.key === SLOT_KEY) return true;
  return containsSlot((node.props as { children?: ReactNode }).children, depth + 1);
}

// ---- mounted headers ---------------------------------------------------------------------

function getFiber(element: Element): Fiber | undefined {
  const key = Object.getOwnPropertyNames(element).find((name) => name.startsWith("__reactFiber$"));
  return key ? (element as unknown as Record<string, Fiber>)[key] : undefined;
}

function headerDocuments(): Document[] {
  const docs = new Set<Document>();
  try {
    const main = findSP()?.document;
    if (main) docs.add(main);
  } catch {
    // not ready yet
  }
  try {
    const trees = getGamepadNavigationTrees() as Array<{
      Root?: { Element?: Element };
      m_Root?: { m_element?: Element };
    }> | undefined;
    for (const tree of trees ?? []) {
      const doc = tree.Root?.Element?.ownerDocument ?? tree.m_Root?.m_element?.ownerDocument;
      if (doc) docs.add(doc);
    }
  } catch {
    // not ready yet
  }
  return [...docs];
}

function mountedHeaderFibers(headerExport: HeaderExport): Fiber[] {
  const out = new Set<Fiber>();
  const headerClass = headerClasses().Header;
  for (const doc of headerDocuments()) {
    const elements = new Set<Element>();
    const byId = doc.getElementById("header");
    if (byId) elements.add(byId);
    if (headerClass) doc.querySelectorAll(`.${headerClass}`).forEach((el) => elements.add(el));
    for (const element of elements) {
      let fiber = getFiber(element);
      for (let depth = 0; fiber && depth < 25; depth += 1) {
        if (fiber.elementType === headerExport) {
          out.add(fiber);
          break;
        }
        fiber = fiber.return ?? undefined;
      }
    }
  }
  return [...out];
}

// The header's first hook is a numeric useState that only exists to force re-renders.
function rerender(fiber: Fiber): void {
  const hook = fiber.memoizedState;
  const dispatch = hook?.queue?.dispatch;
  if (typeof hook?.memoizedState === "number" && typeof dispatch === "function") {
    dispatch((value: unknown) => (typeof value === "number" ? value + 1 : value));
  }
}

// ---- public API --------------------------------------------------------------------------

export interface HeaderInjection {
  /** true once Steam's header component was found and patched */
  isActive(): boolean;
  /** re-render mounted headers, e.g. after the position setting changed */
  refresh(): void;
  dispose(): void;
}

export function injectIntoHeader(
  Slot: FC<{ surface: Surface }>,
  getPosition: () => IconPosition,
): HeaderInjection {
  let disposed = false;
  let patch: Patch | undefined;
  let headerExport: HeaderExport | undefined;
  let warned = false;
  const originalTypes = new Map<Fiber, unknown>();

  const warnOnce = (message: string, error?: unknown) => {
    if (warned) return;
    warned = true;
    console.warn(`${LOG} ${message}`, error ?? "");
  };

  const install = () => {
    if (patch || disposed) return;
    try {
      headerExport = findModuleExport(isHeaderExport) as HeaderExport | undefined;
    } catch (error) {
      warnOnce("header lookup failed", error);
    }
    if (!headerExport) return;
    const descriptor = Object.getOwnPropertyDescriptor(headerExport, "type");
    if (!descriptor?.writable) {
      warnOnce("header component is not patchable");
      headerExport = undefined;
      return;
    }
    patch = afterPatch(headerExport, "type", (args: unknown[], result: ReactNode) => {
      if (disposed || !result) return result;
      try {
        if (containsSlot(result)) return result;
        const props = args[0] as { quickAccessHeader?: boolean } | undefined;
        const surface: Surface = props?.quickAccessHeader ? "qam" : "main";
        const slot = createElement(ErrorBoundary, { key: SLOT_KEY }, createElement(Slot, { surface }));
        const preferred = getPosition();
        const other: IconPosition = preferred === "clock" ? "controllers" : "clock";
        let injected = insertSlot(result, slot, ANCHORS[preferred]);
        if (!injected.inserted) injected = insertSlot(result, slot, ANCHORS[other]);
        if (!injected.inserted) {
          warnOnce("no anchor found in the header tree");
          return result;
        }
        return injected.node;
      } catch (error) {
        warnOnce("header injection failed", error);
        return result;
      }
    });
  };

  const adoptMounted = () => {
    if (!patch || !headerExport || disposed) return;
    for (const fiber of mountedHeaderFibers(headerExport)) {
      let changed = false;
      for (const target of [fiber, fiber.alternate]) {
        if (!target || target.type === patch.patchedFunction) continue;
        if (!originalTypes.has(target)) originalTypes.set(target, unwrapStale(target.type));
        target.type = patch.patchedFunction;
        changed = true;
      }
      if (changed) rerender(fiber);
    }
  };

  const tick = () => {
    try {
      install();
      adoptMounted();
    } catch (error) {
      warnOnce("header check failed", error);
    }
  };

  tick();
  const timer = window.setInterval(tick, CHECK_MS);

  return {
    isActive: () => Boolean(patch && !disposed),
    refresh: () => {
      if (!headerExport || disposed) return;
      mountedHeaderFibers(headerExport).forEach(rerender);
    },
    dispose: () => {
      if (disposed) return;
      disposed = true;
      window.clearInterval(timer);
      const fibers = headerExport ? mountedHeaderFibers(headerExport) : [];
      if (patch && !patch.hasUnpatched) {
        try {
          patch.unpatch();
        } catch (error) {
          console.warn(`${LOG} unpatch failed`, error);
        }
      }
      if (patch) {
        // Headers mounted after the patch hold the wrapper too: give every one the original.
        const wrapper = patch.patchedFunction;
        const targets = new Set<Fiber>(originalTypes.keys());
        fibers.forEach((fiber) => [fiber, fiber.alternate].forEach((f) => f && targets.add(f)));
        for (const fiber of targets) {
          if (fiber.type === wrapper) fiber.type = originalTypes.get(fiber) ?? patch.original;
        }
      }
      originalTypes.clear();
      fibers.forEach(rerender);
    },
  };
}
