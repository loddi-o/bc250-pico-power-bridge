// Collapsible Quick Access section: the header is a focusable row (A on the controller, or a
// tap) that opens and closes it. Open/closed is saved in the plugin settings.

import { Field, PanelSection, PanelSectionRow } from "@decky/ui";
import type { FC, ReactNode } from "react";
import { FaChevronDown, FaChevronUp } from "react-icons/fa";
import { T } from "./i18n";
import { isOpen, type SectionId, type Settings } from "./settings";
import { updateSettings } from "./store";

export const Section: FC<{ id: SectionId; settings: Settings; note?: ReactNode; children: ReactNode }> = ({
  id,
  settings,
  note,
  children,
}) => {
  const open = isOpen(settings, id);
  const toggle = () => updateSettings({ [`open_${id}`]: !open } as Partial<Settings>);
  return (
    <PanelSection>
      <PanelSectionRow>
        <Field
          label={<span style={{ fontWeight: "bold", textTransform: "uppercase", letterSpacing: "0.04em" }}>{T.sections[id]}</span>}
          description={!open ? note : undefined}
          focusable={true}
          highlightOnFocus={true}
          onActivate={toggle}
          onClick={toggle}
          bottomSeparator={open ? "standard" : "none"}
          childrenContainerWidth="min"
        >
          {open ? <FaChevronUp /> : <FaChevronDown />}
        </Field>
      </PanelSectionRow>
      {open && children}
    </PanelSection>
  );
};
