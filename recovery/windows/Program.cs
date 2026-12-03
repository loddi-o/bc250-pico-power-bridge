using System;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace PS250Ripristino
{
    internal static class Program
    {
        [STAThread]
        static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }

    /// <summary>
    /// One window: the bundled recovery file (or another one), the "RP2350" drive of a Pico in
    /// BOOTSEL, a button that copies the file onto it. The bootrom writes the flash as the file
    /// arrives and restarts the Pico at the end; an interrupted copy leaves it in BOOTSEL.
    /// </summary>
    internal sealed class MainForm : Form
    {
        static readonly bool It = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "it";
        static string T(string it, string en) => It ? it : en;

        const string Repo = "https://github.com/loddi-o/bc250-pico-power-bridge";
        static readonly Color Bad = Color.FromArgb(0xC0, 0x30, 0x30);
        static readonly Color Good = Color.FromArgb(0x1E, 0x8E, 0x3E);

        byte[] image;
        Uf2Info info;
        string drive;
        bool busy;

        readonly Label fileLabel = Wrapping();
        readonly Label driveLabel = Wrapping();
        readonly Label resultLabel = Wrapping();
        readonly Button pickButton = new Button { AutoSize = true };
        readonly Button goButton = new Button { AutoSize = true, Padding = new Padding(12, 6, 12, 6) };
        readonly ProgressBar bar = new ProgressBar { Width = 500, Height = 18, Visible = false };
        readonly Timer poll = new Timer { Interval = 1000 };

        public MainForm()
        {
            Text = T("PS250 · Ripristino del Pico", "PS250 · Pico recovery");
            Font = SystemFonts.MessageBoxFont;
            AutoScaleMode = AutoScaleMode.Dpi;
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            AutoSize = true;
            AutoSizeMode = AutoSizeMode.GrowAndShrink;

            var title = Wrapping();
            title.Font = new Font(Font.FontFamily, Font.Size * 1.5f, FontStyle.Bold);
            title.Text = T("Ripristina il firmware del Pico", "Restore the Pico firmware");

            var intro = Wrapping();
            intro.Text = T(
                "Per un Pico che non parte più o che deve tornare a un firmware PS250 pulito. " +
                "Impostazioni e controller abbinati restano.",
                "For a Pico that no longer starts, or that should go back to a clean PS250 firmware. " +
                "Settings and paired controllers are kept.");

            var steps = Wrapping();
            steps.Text = T(
                "1. Spegni la BC-250.\n" +
                "2. Porta il Pico in BOOTSEL. Se nella flash non c'è un firmware valido, ci va da solo. Se il firmware funziona, nel plugin " +
                "(sezione Firmware) attiva «Modalità aggiornamento al prossimo collegamento».\n" +
                "3. Collega il Pico a questo PC: compare l'unità «RP2350».",
                "1. Switch the BC-250 off.\n" +
                "2. Get the Pico into BOOTSEL. If the flash holds no valid firmware, it goes there by itself. If the firmware works, " +
                "turn on “Update mode on next connection” in the plugin (Firmware section).\n" +
                "3. Plug the Pico into this PC: an “RP2350” drive appears.");

            pickButton.Text = T("Scegli un altro file…", "Choose another file…");
            pickButton.Click += (s, e) => PickFile();
            goButton.Text = T("Ripristina il firmware", "Restore the firmware");
            goButton.Font = new Font(Font, FontStyle.Bold);
            goButton.Click += async (s, e) => await Restore();

            var link = new LinkLabel { Text = Repo.Replace("https://", ""), AutoSize = true, Margin = new Padding(3, 12, 3, 3) };
            link.LinkClicked += (s, e) => Process.Start(new ProcessStartInfo(Repo) { UseShellExecute = true });

            var fileRow = new FlowLayoutPanel { AutoSize = true, FlowDirection = FlowDirection.TopDown, WrapContents = false, Margin = new Padding(0, 12, 0, 0) };
            fileRow.Controls.Add(fileLabel);
            fileRow.Controls.Add(pickButton);

            var layout = new TableLayoutPanel { AutoSize = true, ColumnCount = 1, Padding = new Padding(16), Dock = DockStyle.Fill };
            foreach (Control c in new Control[] { title, intro, steps, fileRow, driveLabel, goButton, bar, resultLabel, link })
            {
                if (c is Label && c != title) c.Margin = new Padding(3, 8, 3, 3);
                layout.Controls.Add(c);
            }
            goButton.Margin = new Padding(3, 12, 3, 3);
            Controls.Add(layout);

            LoadBundled();
            FindDrive();
            poll.Tick += (s, e) => { if (!busy) FindDrive(); };
            poll.Start();
        }

        static Label Wrapping() => new Label { AutoSize = true, MaximumSize = new Size(520, 0) };

        // ---- file ------------------------------------------------------------------------------

        void LoadBundled()
        {
            using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("ps250-ripristino.uf2"))
            {
                if (s == null) { ShowFile(null, null, T("Nessun file incluso: scegline uno.", "No bundled file: choose one.")); return; }
                var data = new byte[s.Length];
                int at = 0;
                while (at < data.Length) at += s.Read(data, at, data.Length - at);
                UseFile(data, T("incluso", "bundled"));
            }
        }

        void PickFile()
        {
            using (var dialog = new OpenFileDialog { Filter = "UF2 (*.uf2)|*.uf2", Title = pickButton.Text })
            {
                if (dialog.ShowDialog(this) != DialogResult.OK) return;
                try { UseFile(File.ReadAllBytes(dialog.FileName), Path.GetFileName(dialog.FileName)); }
                catch (IOException ex) { ShowFile(null, null, ex.Message); }
            }
        }

        void UseFile(byte[] data, string source)
        {
            try
            {
                Uf2Info checkedInfo = Uf2.Check(data);
                ShowFile(data, checkedInfo, null);
                fileLabel.Text = T("Firmware: ", "Firmware: ") + $"{checkedInfo.Name} ({checkedInfo.Built} UTC) · {source}";
            }
            catch (Uf2Exception ex)
            {
                ShowFile(null, null, FileError(ex.Code));
            }
        }

        void ShowFile(byte[] data, Uf2Info checkedInfo, string error)
        {
            image = data;
            info = checkedInfo;
            resultLabel.Text = "";
            fileLabel.ForeColor = error == null ? ForeColor : Bad;
            if (error != null) fileLabel.Text = error;
            UpdateButtons();
        }

        static string FileError(string code)
        {
            switch (code)
            {
                case "format": return T("Il file non è un .uf2 valido.", "The file is not a valid .uf2.");
                case "rp2040": return T("Questo firmware è per RP2040 (Pico 1), non per il Pico 2 W.", "This firmware is for RP2040 (Pico 1), not for the Pico 2 W.");
                case "update": return T("Questo non è un file di ripristino: il file di aggiornamento si carica con il plugin. Serve ps250-X.Y.Z-ripristino.uf2.",
                                        "This is not a recovery file: the update file is loaded with the plugin. Use ps250-X.Y.Z-ripristino.uf2.");
                case "range": return T("Il file scriverebbe sopra impostazioni e abbinamenti: rifiutato.", "The file would overwrite settings and pairings: refused.");
                case "start": return T("Il file non contiene un firmware avviabile dall'inizio della flash.", "The file has no firmware that starts from the beginning of the flash.");
                case "notps250": return T("Non è un firmware PS250: rifiutato per sicurezza.", "Not a PS250 firmware: refused for safety.");
                default: return T("Struttura del file non supportata.", "Unsupported file layout.");
            }
        }

        // ---- drive -----------------------------------------------------------------------------

        static string[] Rp2350Drives()
        {
            return DriveInfo.GetDrives()
                .Where(d => d.DriveType == DriveType.Removable && d.IsReady)
                .Where(d =>
                {
                    try
                    {
                        string infoFile = Path.Combine(d.RootDirectory.FullName, "INFO_UF2.TXT");
                        return File.Exists(infoFile) && File.ReadAllText(infoFile).Contains("RP2350");
                    }
                    catch (Exception) { return false; }
                })
                .Select(d => d.RootDirectory.FullName)
                .ToArray();
        }

        void FindDrive()
        {
            string[] drives;
            try { drives = Rp2350Drives(); } catch (Exception) { drives = new string[0]; }
            drive = drives.Length == 1 ? drives[0] : null;
            if (drives.Length == 0)
            {
                driveLabel.ForeColor = ForeColor;
                driveLabel.Text = T("In attesa dell'unità «RP2350»…", "Waiting for the “RP2350” drive…");
            }
            else if (drives.Length > 1)
            {
                driveLabel.ForeColor = Bad;
                driveLabel.Text = T("Più di un Pico in BOOTSEL: lasciane collegato uno solo.", "More than one Pico in BOOTSEL: leave only one connected.");
            }
            else
            {
                driveLabel.ForeColor = Good;
                driveLabel.Text = T($"Pico in BOOTSEL trovato: unità {drive}. Assicurati che sia quello del bridge.",
                                    $"Pico in BOOTSEL found: drive {drive}. Make sure it is the bridge's one.");
            }
            UpdateButtons();
        }

        void UpdateButtons()
        {
            goButton.Enabled = !busy && image != null && drive != null;
            pickButton.Enabled = !busy;
        }

        // ---- copy ------------------------------------------------------------------------------

        async Task Restore()
        {
            if (busy || image == null || drive == null) return;
            string question = T(
                $"Il Pico sull'unità {drive} verrà riprogrammato con {info.Name}. Impostazioni e abbinamenti restano.\n\nNon scollegarlo finché non si riavvia. Continuare?",
                $"The Pico on drive {drive} will be reprogrammed with {info.Name}. Settings and pairings are kept.\n\nDo not unplug it until it restarts. Continue?");
            if (MessageBox.Show(this, question, Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Question) != DialogResult.OK) return;

            busy = true;
            UpdateButtons();
            resultLabel.ForeColor = ForeColor;
            resultLabel.Text = T("Copia in corso…", "Copying…");
            bar.Value = 0;
            bar.Visible = true;

            byte[] data = image;
            string root = drive;
            string target = Path.Combine(root, "ps250-ripristino.uf2");
            long written = 0;
            Exception failure = null;
            try
            {
                await Task.Run(() =>
                {
                    const int Chunk = 64 * 1024;
                    using (var fs = new FileStream(target, FileMode.Create, FileAccess.Write, FileShare.None, Chunk, FileOptions.WriteThrough))
                    {
                        for (int o = 0; o < data.Length; o += Chunk)
                        {
                            int n = Math.Min(Chunk, data.Length - o);
                            fs.Write(data, o, n);
                            written = o + n;
                            int pct = (int)(100 * written / data.Length);
                            BeginInvoke((Action)(() => bar.Value = pct));
                        }
                        fs.Flush(true);
                    }
                });
            }
            catch (Exception ex)
            {
                failure = ex; // also normal right at the end: the Pico restarts as soon as it has every block
            }

            bool restarted = written == data.Length && await DriveGone(root, 15000);
            bar.Visible = false;
            if (restarted)
            {
                resultLabel.ForeColor = Good;
                resultLabel.Text = T($"Fatto: il Pico è ripartito con {info.Name}. Scollegalo e rimettilo nella BC-250.",
                                     $"Done: the Pico restarted with {info.Name}. Unplug it and put it back in the BC-250.");
            }
            else if (written == data.Length)
            {
                resultLabel.ForeColor = Bad;
                resultLabel.Text = T("Copia finita, ma il Pico non si è riavviato: il file potrebbe non essere stato accettato. Scollega e ricollega il Pico in BOOTSEL e riprova.",
                                     "Copy finished, but the Pico did not restart: the file may not have been accepted. Unplug the Pico, put it back in BOOTSEL and try again.");
            }
            else
            {
                resultLabel.ForeColor = Bad;
                resultLabel.Text = T($"Copia interrotta ({failure?.Message}). Il Pico resta in BOOTSEL: ricollegalo e ripeti.",
                                     $"Copy interrupted ({failure?.Message}). The Pico stays in BOOTSEL: reconnect it and repeat.");
            }
            busy = false;
            FindDrive();
        }

        static async Task<bool> DriveGone(string root, int ms)
        {
            var clock = Stopwatch.StartNew();
            while (clock.ElapsedMilliseconds < ms)
            {
                bool present;
                try { present = Rp2350Drives().Contains(root); } catch (Exception) { present = false; }
                if (!present) return true;
                await Task.Delay(500);
            }
            return false;
        }
    }
}
