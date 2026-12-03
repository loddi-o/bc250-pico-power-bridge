using System;
using System.Text;
using System.Text.RegularExpressions;

namespace PS250Ripristino
{
    /// <summary>A PS250 recovery file, as checked by <see cref="Uf2.Check"/>.</summary>
    internal sealed class Uf2Info
    {
        public string Name;   // "PS250 0.5.0"
        public string Built;  // "2026-12-03 08:00" (UTC)
        public long Bytes;    // flash bytes it writes
    }

    internal sealed class Uf2Exception : Exception
    {
        public readonly string Code;
        public Uf2Exception(string code) : base(code) { Code = code; }
    }

    /// <summary>
    /// The only files this tool writes: ps250-X.Y.Z-ripristino.uf2. That means every block in the
    /// absolute family, the start of the flash included and nothing at or past 0x3FC000 (settings
    /// and pairings), a PICOBIN block in the first sector, and the PS250 name inside. The same
    /// rules as Core.parseUf2 in recovery/ui/index.html, minus the plain (0.4.x) images.
    /// </summary>
    internal static class Uf2
    {
        const uint Magic0 = 0x0A324655, Magic1 = 0x9E5D5157, MagicEnd = 0x0AB16F30;
        const uint FlagNotMainFlash = 0x1, FlagFamily = 0x2000;
        const uint FamilyRp2040 = 0xE48BFF56, FamilyAbsolute = 0xE48BFF57;
        const uint FamilyArmS = 0xE48BFF59, FamilyRiscV = 0xE48BFF5A, FamilyArmNs = 0xE48BFF5B;
        const uint FlashBase = 0x10000000, FlashLimit = 0x103FC000, ErrataBlock = 0x10FFFF00;
        const uint PicobinStart = 0xFFFFDED3;
        const int Page = 256, Sector = 4096;

        static readonly Regex Name = new Regex(@"PS250 (\d+\.\d+\.\d+) \((\d{4}-\d{2}-\d{2} \d{2}:\d{2})\)");

        public static Uf2Info Check(byte[] file)
        {
            if (file == null || file.Length == 0 || file.Length % 512 != 0) throw new Uf2Exception("format");
            var latin1 = Encoding.GetEncoding(28591);
            var text = new StringBuilder();
            var sector0 = new byte[Sector];
            for (int i = 0; i < Sector; i++) sector0[i] = 0xFF;
            bool start = false;
            long pages = 0;

            for (int o = 0; o < file.Length; o += 512)
            {
                if (U32(file, o) != Magic0 || U32(file, o + 4) != Magic1 || U32(file, o + 508) != MagicEnd)
                    throw new Uf2Exception("format");
                uint flags = U32(file, o + 8), addr = U32(file, o + 12), size = U32(file, o + 16);
                if ((flags & FlagNotMainFlash) != 0) continue;
                uint family = (flags & FlagFamily) != 0 ? U32(file, o + 28) : 0;
                if (family == FamilyAbsolute && addr == ErrataBlock) continue; // RP2350-E10 workaround block
                if (family == FamilyRp2040) throw new Uf2Exception("rp2040");
                if (family == FamilyArmS || family == FamilyArmNs || family == FamilyRiscV) throw new Uf2Exception("update");
                if (family != FamilyAbsolute) throw new Uf2Exception("family");
                if (size != Page || addr % Page != 0) throw new Uf2Exception("layout");
                if (addr < FlashBase || addr + Page > FlashLimit) throw new Uf2Exception("range");
                if (addr < FlashBase + Sector) Buffer.BlockCopy(file, o + 32, sector0, (int)(addr - FlashBase), Page);
                if (addr == FlashBase) start = true;
                pages++;
                text.Append(latin1.GetString(file, o + 32, Page));
            }
            if (pages == 0 || !start) throw new Uf2Exception("start");

            bool bootable = false;
            for (int i = 0; i + 4 <= Sector && !bootable; i += 4) bootable = U32(sector0, i) == PicobinStart;
            if (!bootable) throw new Uf2Exception("start");

            Match m = Name.Match(text.ToString());
            if (!m.Success) throw new Uf2Exception("notps250");
            return new Uf2Info { Name = "PS250 " + m.Groups[1].Value, Built = m.Groups[2].Value, Bytes = pages * Page };
        }

        static uint U32(byte[] b, int o) => (uint)(b[o] | b[o + 1] << 8 | b[o + 2] << 16 | b[o + 3] << 24);
    }
}
