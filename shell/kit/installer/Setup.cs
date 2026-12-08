// Lost Planet Combined - the installer window (Installer, 2026-12-04).
//
// What the tester sees instead of the console. All rules and steps stay in setup\Setup.ps1 (the engine): this window
// asks it to check the folders (-Detect, JSON), runs it hidden with -Yes -Target -LP2 -LP1 and shows its progress from
// <Target>\setup\status.json. Notes: notes\shell.md "Installer window".
//
//   Setup.exe [--lp2 <dir>] [--lp1 <dir>] [--target <dir>] [--no-steam] [--no-shortcut] [--scale <f>]
//             [--script <file>]     (tests: drive the window from a command file, off screen, with screenshots)
//             [--make-ico <file>]   (build: write our icon)
//
// Build: shell\kit\installer\build.bat (Windows' own .NET Framework 4.8 csc.exe, so C# 5; nothing to install).
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

[assembly: AssemblyTitle("Lost Planet Combined setup")]
[assembly: AssemblyProduct("Lost Planet Combined")]
[assembly: AssemblyDescription("Installer window for the Lost Planet Combined tester kit")]
[assembly: AssemblyVersion("1.0.0.0")]

namespace Lpc.Installer
{
    // ------------------------------------------------------------------ look: our menus' colours (dll\src\ui\ui_internal.h)
    static class Theme
    {
        public static readonly Color BgTop = Color.FromArgb(26, 33, 43);
        public static readonly Color BgBot = Color.FromArgb(11, 15, 21);
        public static readonly Color Panel = Color.FromArgb(21, 28, 37);
        public static readonly Color Field = Color.FromArgb(14, 19, 26);
        public static readonly Color Edge = Color.FromArgb(62, 77, 94);
        public static readonly Color EdgeHi = Color.FromArgb(98, 116, 136);
        public static readonly Color Orange = Color.FromArgb(255, 122, 26);
        public static readonly Color OrangeDark = Color.FromArgb(196, 86, 10);
        public static readonly Color OrangeText = Color.FromArgb(255, 176, 112);
        public static readonly Color Ice = Color.FromArgb(232, 240, 248);
        public static readonly Color IceDim = Color.FromArgb(176, 192, 206);
        public static readonly Color Muted = Color.FromArgb(120, 136, 150);
        public static readonly Color Ok = Color.FromArgb(110, 204, 126);
        public static readonly Color Bad = Color.FromArgb(244, 104, 88);
        public static readonly Color Warn = Color.FromArgb(242, 192, 86);
        public static string Head = "Segoe UI Semibold", HeadLight = "Segoe UI Light", Body = "Segoe UI", BodyBold = "Segoe UI Semibold";
        static Theme()
        {
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            using (var fc = new InstalledFontCollection()) foreach (var f in fc.Families) names.Add(f.Name);
            if (names.Contains("Bahnschrift SemiBold")) Head = "Bahnschrift SemiBold";
            else if (names.Contains("Bahnschrift")) Head = "Bahnschrift";
            if (names.Contains("Bahnschrift Light")) HeadLight = "Bahnschrift Light";
        }
        public static Font F(string family, float px, float scale, FontStyle st = FontStyle.Regular)
        {
            return new Font(family, Math.Max(6f, px * scale), st, GraphicsUnit.Pixel);
        }
        public static GraphicsPath Round(RectangleF r, float rad)
        {
            var p = new GraphicsPath();
            if (rad <= 0.5f) { p.AddRectangle(r); return p; }
            float d = rad * 2;
            p.AddArc(r.X, r.Y, d, d, 180, 90); p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
            p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90); p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
            p.CloseFigure();
            return p;
        }
        // our own small mark: a thermal-orange ring around an ice-white planet (no Capcom art)
        public static Bitmap Mark(int size)
        {
            var b = new Bitmap(size, size, PixelFormat.Format32bppArgb);
            using (var g = Graphics.FromImage(b))
            {
                g.SmoothingMode = SmoothingMode.AntiAlias;
                float s = size;
                using (var bg = new SolidBrush(Color.FromArgb(255, 18, 24, 32))) g.FillEllipse(bg, s * 0.02f, s * 0.02f, s * 0.96f, s * 0.96f);
                using (var pen = new Pen(Orange, Math.Max(1.5f, s * 0.11f))) g.DrawEllipse(pen, s * 0.12f, s * 0.12f, s * 0.76f, s * 0.76f);
                using (var ice = new SolidBrush(Ice)) g.FillEllipse(ice, s * 0.33f, s * 0.33f, s * 0.34f, s * 0.34f);
                using (var pen = new Pen(Color.FromArgb(255, 18, 24, 32), Math.Max(1f, s * 0.05f)))
                    g.DrawLine(pen, s * 0.30f, s * 0.58f, s * 0.70f, s * 0.42f);
            }
            return b;
        }
        public static void WriteIco(string path)
        {
            int[] sizes = { 16, 24, 32, 48, 64, 256 };
            var pngs = new List<byte[]>();
            foreach (int z in sizes) using (var bm = Mark(z)) using (var ms = new MemoryStream()) { bm.Save(ms, ImageFormat.Png); pngs.Add(ms.ToArray()); }
            using (var w = new BinaryWriter(File.Create(path)))
            {
                w.Write((short)0); w.Write((short)1); w.Write((short)sizes.Length);
                int off = 6 + 16 * sizes.Length;
                for (int i = 0; i < sizes.Length; i++)
                {
                    w.Write((byte)(sizes[i] >= 256 ? 0 : sizes[i])); w.Write((byte)(sizes[i] >= 256 ? 0 : sizes[i]));
                    w.Write((byte)0); w.Write((byte)0); w.Write((short)1); w.Write((short)32);
                    w.Write(pngs[i].Length); w.Write(off); off += pngs[i].Length;
                }
                foreach (var p in pngs) w.Write(p);
            }
        }
    }

    // ------------------------------------------------------------------ JSON (the .NET Framework's own serializer)
    static class J
    {
        static readonly JavaScriptSerializer js = new JavaScriptSerializer { MaxJsonLength = 1 << 24 };
        public static Dictionary<string, object> Parse(string s)
        {
            try { return js.DeserializeObject(s) as Dictionary<string, object>; } catch { return null; }
        }
        public static object Get(object o, params string[] path)
        {
            foreach (var k in path)
            {
                var d = o as Dictionary<string, object>;
                if (d == null || !d.TryGetValue(k, out o)) return null;
            }
            return o;
        }
        public static string S(object o, params string[] p) { var v = Get(o, p); return v == null ? null : Convert.ToString(v, CultureInfo.InvariantCulture); }
        public static bool B(object o, params string[] p) { var v = Get(o, p); return v is bool && (bool)v; }
        public static double D(object o, params string[] p)
        {
            var v = Get(o, p);
            if (v == null) return 0;
            try { return Convert.ToDouble(v, CultureInfo.InvariantCulture); } catch { return 0; }
        }
        public static List<string> L(object o, params string[] p)
        {
            var r = new List<string>();
            var a = Get(o, p) as object[];
            if (a == null) { var al = Get(o, p) as System.Collections.ArrayList; if (al != null) a = al.ToArray(); }
            if (a != null) foreach (var x in a) r.Add(Convert.ToString(x, CultureInfo.InvariantCulture));
            return r;
        }
    }

    // ------------------------------------------------------------------ the engine: setup\Setup.ps1
    static class Engine
    {
        public static string Kit, Script;
        public static string PowerShell
        {
            get
            {
                string p = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe");
                return File.Exists(p) ? p : "powershell.exe";
            }
        }
        // one argument quoted the way CommandLineToArgvW reads it back
        public static string Q(string a)
        {
            if (a.Length > 0 && a.IndexOfAny(new[] { ' ', '\t', '"' }) < 0) return a;
            var sb = new StringBuilder("\"");
            int bs = 0;
            foreach (char c in a)
            {
                if (c == '\\') { bs++; continue; }
                if (c == '"') { sb.Append('\\', bs * 2 + 1); sb.Append('"'); bs = 0; continue; }
                sb.Append('\\', bs); bs = 0; sb.Append(c);
            }
            sb.Append('\\', bs * 2); sb.Append('"');
            return sb.ToString();
        }
        public static string Args(IEnumerable<string> extra)
        {
            var sb = new StringBuilder("-NoProfile -ExecutionPolicy Bypass -File " + Q(Script));
            foreach (var a in extra) sb.Append(' ').Append(Q(a));
            return sb.ToString();
        }
        public static ProcessStartInfo Info(IEnumerable<string> extra)
        {
            var si = new ProcessStartInfo(PowerShell, Args(extra));
            si.UseShellExecute = false; si.CreateNoWindow = true; si.WindowStyle = ProcessWindowStyle.Hidden;
            si.RedirectStandardOutput = true; si.RedirectStandardError = true; si.RedirectStandardInput = true;
            si.WorkingDirectory = Kit;
            var oem = Encoding.GetEncoding(CultureInfo.CurrentCulture.TextInfo.OEMCodePage);
            si.StandardOutputEncoding = oem; si.StandardErrorEncoding = oem;
            return si;
        }
        // Setup.ps1 -Detect: the folder checks (blocking; call from a worker thread)
        public static Dictionary<string, object> Detect(string lp2, string lp1, string target, bool noSteam, out string error)
        {
            error = null;
            var a = new List<string> { "-Detect" };
            if (!string.IsNullOrEmpty(lp2)) { a.Add("-LP2"); a.Add(lp2); }
            if (!string.IsNullOrEmpty(lp1)) { a.Add("-LP1"); a.Add(lp1); }
            if (!string.IsNullOrEmpty(target)) { a.Add("-Target"); a.Add(target); }
            if (noSteam) a.Add("-NoSteam");
            try
            {
                using (var p = Process.Start(Info(a)))
                {
                    p.StandardInput.Close();
                    var errTask = p.StandardError.ReadToEndAsync();
                    string o = p.StandardOutput.ReadToEnd();
                    p.WaitForExit(120000);
                    foreach (var line in o.Split('\n'))
                    {
                        string l = line.Trim();
                        if (!l.StartsWith("{")) continue;
                        var d = J.Parse(l);
                        if (d == null) continue;
                        if (d.ContainsKey("error") && !d.ContainsKey("lp2")) { error = J.S(d, "error"); return null; }
                        return d;
                    }
                    error = (o + " " + errTask.Result).Trim();
                    if (error.Length > 400) error = error.Substring(0, 400) + "...";
                    if (error.Length == 0) error = "no answer from setup\\Setup.ps1";
                }
            }
            catch (Exception e) { error = e.Message; }
            return null;
        }
    }

    static class Native
    {
        [DllImport("user32.dll")] public static extern bool ReleaseCapture();
        [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, int msg, IntPtr w, IntPtr l);
        [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
        [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
        [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
        [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
        [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
        [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    }

    // ------------------------------------------------------------------ Windows' own folder window (Explorer style)
    static class Picker
    {
        [ComImport, Guid("DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7")] class FileOpenDialogCo { }
        [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IShellItem
        {
            void BindToHandler(IntPtr pbc, ref Guid bhid, ref Guid riid, out IntPtr ppv);
            void GetParent(out IShellItem ppsi);
            void GetDisplayName(uint sigdn, [MarshalAs(UnmanagedType.LPWStr)] out string name);
            void GetAttributes(uint mask, out uint attribs);
            void Compare(IShellItem psi, uint hint, out int order);
        }
        [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IFileOpenDialog
        {
            [PreserveSig] int Show(IntPtr owner);
            void SetFileTypes(uint n, IntPtr specs);
            void SetFileTypeIndex(uint i);
            void GetFileTypeIndex(out uint i);
            void Advise(IntPtr sink, out uint cookie);
            void Unadvise(uint cookie);
            void SetOptions(uint fos);
            void GetOptions(out uint fos);
            void SetDefaultFolder(IShellItem psi);
            void SetFolder(IShellItem psi);
            void GetFolder(out IShellItem psi);
            void GetCurrentSelection(out IShellItem psi);
            void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
            void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
            void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
            void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
            void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
            void GetResult(out IShellItem psi);
        }
        [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
        static extern void SHCreateItemFromParsingName(string path, IntPtr pbc, ref Guid riid, out IShellItem item);

        // the chosen folder, null on Cancel
        public static string Pick(IWin32Window owner, string title, string start)
        {
            while (!string.IsNullOrEmpty(start) && !Directory.Exists(start)) start = Path.GetDirectoryName(start);
            try
            {
                var d = (IFileOpenDialog)new FileOpenDialogCo();
                d.SetOptions(0x20 | 0x40 | 0x800);            // FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST
                d.SetTitle(title);
                d.SetOkButtonLabel("Select folder");
                if (!string.IsNullOrEmpty(start))
                {
                    Guid iid = typeof(IShellItem).GUID; IShellItem si;
                    SHCreateItemFromParsingName(start, IntPtr.Zero, ref iid, out si);
                    d.SetFolder(si);
                }
                int hr = d.Show(owner.Handle);
                if (hr == unchecked((int)0x800704C7)) return null;   // cancelled
                if (hr != 0) Marshal.ThrowExceptionForHR(hr);
                IShellItem r; d.GetResult(out r);
                string path; r.GetDisplayName(0x80058000, out path);  // SIGDN_FILESYSPATH
                return path;
            }
            catch (InvalidCastException) { }
            catch (COMException) { }
            using (var fb = new FolderBrowserDialog())
            {
                fb.Description = title; fb.ShowNewFolderButton = true;
                if (!string.IsNullOrEmpty(start)) fb.SelectedPath = start;
                return fb.ShowDialog(owner) == DialogResult.OK ? fb.SelectedPath : null;
            }
        }
    }

    // ------------------------------------------------------------------ controls in our look
    class LpButton : Button
    {
        public bool Primary;
        public float Zoom = 1f;
        bool hover, down;
        public LpButton()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            FlatStyle = FlatStyle.Flat; Cursor = Cursors.Hand; UseMnemonic = true;
        }
        protected override void OnMouseEnter(EventArgs e) { hover = true; Invalidate(); base.OnMouseEnter(e); }
        protected override void OnMouseLeave(EventArgs e) { hover = false; down = false; Invalidate(); base.OnMouseLeave(e); }
        protected override void OnMouseDown(MouseEventArgs e) { down = true; Invalidate(); base.OnMouseDown(e); }
        protected override void OnMouseUp(MouseEventArgs e) { down = false; Invalidate(); base.OnMouseUp(e); }
        protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
        protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
        protected override void OnEnabledChanged(EventArgs e) { Invalidate(); base.OnEnabledChanged(e); }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;
            var parentBg = Parent != null ? Parent.BackColor : Theme.BgBot;
            g.Clear(parentBg);
            var r = new RectangleF(0.5f, 0.5f, Width - 1.5f, Height - 1.5f);
            float rad = 3 * Zoom;
            Color fill, edge, text;
            if (!Enabled) { fill = Color.FromArgb(24, 31, 40); edge = Color.FromArgb(44, 54, 66); text = Color.FromArgb(84, 98, 112); }
            else if (Primary)
            {
                fill = down ? Theme.OrangeDark : hover ? Color.FromArgb(255, 146, 64) : Theme.Orange;
                edge = Focused ? Theme.Ice : fill; text = Color.FromArgb(20, 14, 8);
            }
            else
            {
                fill = down ? Color.FromArgb(22, 28, 36) : hover ? Color.FromArgb(44, 56, 70) : Theme.Panel;
                edge = Focused ? Theme.Orange : hover ? Theme.EdgeHi : Theme.Edge; text = hover || Focused ? Theme.Ice : Theme.IceDim;
            }
            using (var p = Theme.Round(r, rad))
            {
                using (var b = new SolidBrush(fill)) g.FillPath(b, p);
                using (var pen = new Pen(edge, Focused ? 2f * Zoom : 1f)) g.DrawPath(pen, p);
            }
            if (Enabled && !Primary && Focused)   // the orange edge bar our menus put on the selected row
                using (var b = new SolidBrush(Theme.Orange)) g.FillRectangle(b, 0, Height * 0.25f, 3 * Zoom, Height * 0.5f);
            TextRenderer.DrawText(g, Text, Font, ClientRectangle, text,
                TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis
                | (ShowKeyboardCues ? 0 : TextFormatFlags.HidePrefix));
        }
    }

    // a path field: borderless TextBox inside a painted frame (orange edge when focused)
    class PathBox : Control
    {
        public readonly TextBox Box = new TextBox();
        public float Zoom = 1f;
        public PathBox()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            Box.BorderStyle = BorderStyle.None; Box.BackColor = Theme.Field; Box.ForeColor = Theme.Ice;
            Controls.Add(Box);
            Box.GotFocus += delegate { Invalidate(); };
            Box.LostFocus += delegate { Invalidate(); };
            BackColor = Theme.Field;
        }
        protected override void OnLayout(LayoutEventArgs e)
        {
            base.OnLayout(e);
            int pad = (int)(10 * Zoom);
            Box.Font = Font;
            Box.SetBounds(pad, Math.Max(1, (Height - Box.PreferredHeight) / 2), Math.Max(10, Width - 2 * pad), Box.PreferredHeight);
        }
        protected override void OnGotFocus(EventArgs e) { Box.Focus(); }
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.Clear(Theme.Field);
            bool f = Box.Focused;
            using (var pen = new Pen(f ? Theme.Orange : Theme.Edge, f ? 2f : 1f))
                g.DrawRectangle(pen, f ? 1 : 0, f ? 1 : 0, Width - (f ? 2 : 1), Height - (f ? 2 : 1));
        }
    }

    // painted text (icon + wrapped lines), never steals focus
    class Painted : Control
    {
        public Action<Graphics, Painted> Draw;
        public Painted()
        {
            SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw | ControlStyles.SupportsTransparentBackColor, true);
            SetStyle(ControlStyles.Selectable, false);
            TabStop = false;
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            e.Graphics.Clear(BackColor);
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            e.Graphics.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;
            if (Draw != null) Draw(e.Graphics, this);
        }
    }

    // ------------------------------------------------------------------ the window
    class Opts
    {
        public string Lp2, Lp1, Target, Script;
        public bool NoSteam, NoShortcut;
        public float Scale;
    }

    class Row
    {
        public string Key, Title, Hint, PickTitle;
        public Painted Label, Status;
        public PathBox Path;
        public LpButton Browse;
        public bool Ok, Checking;
        public string Problem, Fix, Note;
    }

    class SetupForm : Form
    {
        const int W = 780, H = 600, HeadH = 96;
        readonly Opts opt;
        float S = 1f;
        Font fTitle, fSub, fHead, fBody, fSmall, fBtn, fBtnBig, fStage, fBig;

        // pages
        readonly Panel pageSetup = new Panel(), pageRun = new Panel();
        readonly Painted header = new Painted(), intro = new Painted(), space = new Painted();
        readonly Row[] rows;
        readonly LpButton btnInstall = new LpButton(), btnPlay1 = new LpButton(), btnUninstall = new LpButton(), btnLog1 = new LpButton();
        readonly LpButton winMin = new LpButton(), winClose = new LpButton();
        readonly Painted stage = new Painted(), bar = new Painted(), steps = new Painted(), banner = new Painted();
        readonly LpButton btnPlay = new LpButton(), btnStop = new LpButton(), btnLog = new LpButton(), btnBack = new LpButton(), btnRetry = new LpButton();
        // overlay dialog
        readonly Panel overlay = new Panel();
        readonly Painted ovText = new Painted();
        readonly List<LpButton> ovButtons = new List<LpButton>();
        Bitmap ovBack;
        string ovTitle, ovBody;
        Action ovCancel;

        NotifyIcon tray;
        Icon appIcon;

        // detection
        Dictionary<string, object> det;
        int detSeq;
        bool detecting;
        string detError;
        System.Windows.Forms.Timer typeTimer = new System.Windows.Forms.Timer();

        // run
        enum Mode { Setup, Running, Stopping, Done, Failed, Uninstalling }
        Mode mode = Mode.Setup;
        Process child;
        int childPid;
        bool attached;
        DateTime runStart;
        Dictionary<string, object> st;            // last status.json
        string target, game;
        readonly object outLock = new object();
        readonly List<string> outLines = new List<string>();
        long copyBytes = -1, copyBytes0 = -1;
        DateTime copyT0;
        System.Threading.Timer copyTimer;
        readonly System.Windows.Forms.Timer poll = new System.Windows.Forms.Timer();
        bool forceClose, inTray, trayTold, closeAfterStop, stoppedSafely;
        string failWhat, failFix;
        int exitCode = int.MinValue;
        string uninstallMsg;

        static readonly string[] StepIds = { "copy", "unwrap", "files", "lp1", "finish" };
        static readonly string[] StepNames = { "Copy Lost Planet 2", "Unwrap the game program", "Add Lost Planet Combined's files", "Convert Lost Planet 1", "Launcher and shortcut" };
        static readonly string[] StepHints = { "your Steam folder is only read", "Steamless, on your copy only", "our DLLs and settings", "Missions 0 and 1 first, then the other stages", "and a desktop shortcut" };
        static readonly double[] StepWeight = { 0.12, 0.02, 0.01, 0.83, 0.02 };

        public SetupForm(Opts o)
        {
            opt = o;
            Text = "Lost Planet Combined setup";
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            AutoScaleMode = AutoScaleMode.None;
            BackColor = Theme.BgBot;
            KeyPreview = true;
            DoubleBuffered = true;
            using (var bm = Theme.Mark(64)) appIcon = Icon.FromHandle(bm.GetHicon());
            Icon = appIcon;
            if (opt.Script != null) { ShowInTaskbar = false; }

            rows = new[] {
                new Row { Key = "lp2", Title = "LOST PLANET 2", Hint = "Steam version", PickTitle = "Select your Lost Planet 2 folder (the one with LP2DX11.exe)" },
                new Row { Key = "lp1", Title = "LOST PLANET: EXTREME CONDITION", Hint = "Steam, DVD or retail", PickTitle = "Select your Lost Planet: Extreme Condition folder (the one with nativePC)" },
                new Row { Key = "target", Title = "INSTALL FOLDER", Hint = "a new folder; about 22 GB", PickTitle = "Select the install folder for Lost Planet Combined (new or empty)" },
            };

            // header (both pages) with our own window buttons
            header.Draw = DrawHeader;
            header.MouseDown += delegate(object s, MouseEventArgs e) { if (e.Button == MouseButtons.Left) { Native.ReleaseCapture(); Native.SendMessage(Handle, 0xA1, (IntPtr)2, IntPtr.Zero); } };
            Controls.Add(header);
            winMin.Text = "–"; winMin.TabStop = false; winMin.Click += delegate { MinimizeOrTray(); };
            winClose.Text = "✕"; winClose.TabStop = false; winClose.Click += delegate { Close(); };
            header.Controls.Add(winMin); header.Controls.Add(winClose);

            // setup page
            pageSetup.BackColor = Theme.BgBot;
            Controls.Add(pageSetup);
            intro.Draw = delegate(Graphics g, Painted p)
            {
                TextRenderer.DrawText(g, "Builds a separate, playable Lost Planet Combined from your own copies of both games. Your game folders are only read, never changed.",
                    fBody, p.ClientRectangle, Theme.IceDim, TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix);
            };
            pageSetup.Controls.Add(intro);
            int tab = 0;
            foreach (var r in rows)
            {
                var row = r;
                row.Label = new Painted();
                row.Label.Draw = delegate(Graphics g, Painted p) { DrawRowLabel(g, p, row); };
                row.Path = new PathBox();
                row.Path.Box.TabIndex = tab++;
                row.Path.TabIndex = row.Path.Box.TabIndex;
                row.Path.Box.AccessibleName = row.Title + " folder";
                row.Path.Box.TextChanged += delegate { if (!settingText) { row.Checking = true; row.Status.Invalidate(); typeTimer.Stop(); typeTimer.Start(); UpdateButtons(); } };
                row.Path.Box.KeyDown += delegate(object s, KeyEventArgs e) { if (e.KeyCode == Keys.Enter) { e.SuppressKeyPress = true; typeTimer.Stop(); StartDetect(); } };
                row.Browse = new LpButton { Text = "&Browse...", TabIndex = tab++ };
                if (row.Key == "lp1") row.Browse.Text = "B&rowse...";
                if (row.Key == "target") row.Browse.Text = "Br&owse...";
                row.Browse.AccessibleName = "Browse for the " + row.Title + " folder";
                row.Browse.Click += delegate { BrowseRow(row); };
                row.Status = new Painted();
                row.Status.Draw = delegate(Graphics g, Painted p) { DrawRowStatus(g, p, row); };
                pageSetup.Controls.Add(row.Label); pageSetup.Controls.Add(row.Path); pageSetup.Controls.Add(row.Browse); pageSetup.Controls.Add(row.Status);
            }
            typeTimer.Interval = 900;
            typeTimer.Tick += delegate { typeTimer.Stop(); StartDetect(); };
            space.Draw = DrawSpace;
            pageSetup.Controls.Add(space);
            btnInstall.Primary = true; btnInstall.Text = "INSTALL"; btnInstall.TabIndex = tab++;
            btnInstall.Click += delegate { StartInstall(); };
            btnPlay1.Text = "&PLAY"; btnPlay1.TabIndex = tab++; btnPlay1.Click += delegate { Play(); };
            btnUninstall.Text = "&Uninstall"; btnUninstall.TabIndex = tab++; btnUninstall.Click += delegate { AskUninstall(); };
            btnLog1.Text = "Open &log"; btnLog1.TabIndex = tab++; btnLog1.Click += delegate { OpenLog(); };
            pageSetup.Controls.Add(btnInstall); pageSetup.Controls.Add(btnPlay1); pageSetup.Controls.Add(btnUninstall); pageSetup.Controls.Add(btnLog1);

            // run page
            pageRun.BackColor = Theme.BgBot; pageRun.Visible = false;
            Controls.Add(pageRun);
            stage.Draw = DrawStage; bar.Draw = DrawBar; steps.Draw = DrawSteps; banner.Draw = DrawBanner;
            pageRun.Controls.Add(stage); pageRun.Controls.Add(bar); pageRun.Controls.Add(steps); pageRun.Controls.Add(banner);
            btnPlay.Primary = true; btnPlay.Text = "PLAY"; btnPlay.Enabled = false; btnPlay.Click += delegate { Play(); };
            btnStop.Text = "&Stop safely"; btnStop.Click += delegate { AskStop(); };
            btnLog.Text = "Open &log"; btnLog.Click += delegate { OpenLog(); };
            btnBack.Text = "&Back to folders"; btnBack.Click += delegate { BackToSetup(); };
            btnRetry.Text = "&Try again"; btnRetry.Click += delegate { StartInstall(); };
            foreach (var b in new[] { btnPlay, btnRetry, btnStop, btnBack, btnLog }) pageRun.Controls.Add(b);
            btnPlay.TabIndex = 0; btnRetry.TabIndex = 1; btnStop.TabIndex = 2; btnBack.TabIndex = 3; btnLog.TabIndex = 4;

            // overlay dialog
            overlay.Visible = false;
            overlay.BackColor = Theme.BgBot;
            overlay.Paint += DrawOverlay;
            ovText.Draw = DrawOverlayText;
            ovText.BackColor = Theme.Panel;
            overlay.Controls.Add(ovText);
            Controls.Add(overlay);

            poll.Interval = 500;
            poll.Tick += delegate { Poll(); };

            ApplyScale(opt.Scale > 0 ? opt.Scale : 1f, true);
        }

        bool settingText;
        void SetRowText(Row r, string s) { settingText = true; r.Path.Box.Text = s ?? ""; settingText = false; }

        // ------------------------------------------------------------- scale (high DPI, any screen)
        protected override void OnHandleCreated(EventArgs e)
        {
            base.OnHandleCreated(e);
            if (opt.Scale <= 0)
            {
                float dpi = 96f;
                try { dpi = Native.GetDpiForWindow(Handle); } catch { dpi = DeviceDpi; }
                if (dpi < 48) dpi = 96;
                ApplyScale(dpi / 96f, true);
            }
        }
        protected override void WndProc(ref Message m)
        {
            if (m.Msg == 0x02E0 && opt.Scale <= 0)   // WM_DPICHANGED: rebuild at the new size where Windows suggests
            {
                int dpi = (int)((long)m.WParam & 0xFFFF);
                var rc = (Native.RECT)Marshal.PtrToStructure(m.LParam, typeof(Native.RECT));
                ApplyScale(dpi / 96f, false);
                Native.SetWindowPos(Handle, IntPtr.Zero, rc.Left, rc.Top, Sc(W), Sc(H), 0x0014);
                m.Result = IntPtr.Zero;
                return;
            }
            base.WndProc(ref m);
        }
        protected override CreateParams CreateParams
        {
            get { var cp = base.CreateParams; cp.ClassStyle |= 0x20000; /* CS_DROPSHADOW */ cp.Style |= 0x20000; /* WS_MINIMIZEBOX: taskbar minimise */ return cp; }
        }
        protected override bool ShowWithoutActivation { get { return opt.Script != null; } }

        readonly List<Font> retiredFonts = new List<Font>();
        public string TargetDir { get { return target; } }
        int Sc(float v) { return (int)Math.Round(v * S); }
        Color FailColor { get { return stoppedSafely ? Theme.Warn : Theme.Bad; } }

        void ApplyScale(float s, bool place)
        {
            // never larger than the screen's working area (small laptop screens at 200 %)
            var wa = Screen.FromPoint(Cursor.Position).WorkingArea;
            if (opt.Script == null) s = Math.Min(s, Math.Min(wa.Width * 0.95f / W, wa.Height * 0.95f / H));
            S = Math.Max(0.5f, s);
            // old fonts are kept until the window closes: controls may still hold them (disposing one in use crashes
            // the next paint with 'Parameter is not valid'); a few fonts per DPI change cost nothing
            foreach (var f in new[] { fTitle, fSub, fHead, fBody, fSmall, fBtn, fBtnBig, fStage, fBig }) if (f != null) retiredFonts.Add(f);
            fTitle = Theme.F(Theme.Head, 30, S); fSub = Theme.F(Theme.Head, 13, S);
            fHead = Theme.F(Theme.Head, 14, S); fBody = Theme.F(Theme.Body, 14, S); fSmall = Theme.F(Theme.Body, 12.5f, S);
            fBtn = Theme.F(Theme.BodyBold, 14, S); fBtnBig = Theme.F(Theme.Head, 20, S);
            fStage = Theme.F(Theme.Head, 22, S); fBig = Theme.F(Theme.HeadLight, 18, S);
            Size = new Size(Sc(W), Sc(H));
            if (place)
            {
                if (opt.Script != null) Location = new Point(-32000, -32000);   // tests: off screen, never in front
                else Location = new Point(wa.Left + (wa.Width - Width) / 2, wa.Top + (wa.Height - Height) / 2);
            }
            DoLayoutAll();
        }

        void DoLayoutAll()
        {
            SuspendLayout();
            header.SetBounds(0, 0, Width, Sc(HeadH));
            foreach (var b in new[] { winMin, winClose }) { b.Zoom = S; b.Font = fBtn; }
            winClose.SetBounds(Width - Sc(46), Sc(8), Sc(38), Sc(30));
            winMin.SetBounds(Width - Sc(88), Sc(8), Sc(38), Sc(30));
            int top = Sc(HeadH), pw = Width, ph = Height - top;
            pageSetup.SetBounds(0, top, pw, ph); pageRun.SetBounds(0, top, pw, ph);
            int m = Sc(32), cw = pw - 2 * m;
            // setup page
            intro.SetBounds(m, Sc(10), cw, Sc(40));
            int y = Sc(58), bw = Sc(124), rh = Sc(102);
            foreach (var r in rows)
            {
                r.Label.SetBounds(m, y, cw, Sc(22));
                r.Path.Zoom = S; r.Path.Font = fBody;
                r.Path.SetBounds(m, y + Sc(24), cw - bw - Sc(10), Sc(34));
                r.Browse.Zoom = S; r.Browse.Font = fBtn;
                r.Browse.SetBounds(m + cw - bw, y + Sc(24), bw, Sc(34));
                r.Status.SetBounds(m, y + Sc(62), cw, Sc(38));
                y += rh;
            }
            space.SetBounds(m, y + Sc(2), cw, Sc(44));
            int by = ph - Sc(76);
            btnInstall.Zoom = S; btnInstall.Font = fBtnBig; btnInstall.SetBounds(pw - m - Sc(230), by, Sc(230), Sc(54));
            btnPlay1.Zoom = S; btnPlay1.Font = fBtn; btnPlay1.SetBounds(pw - m - Sc(230) - Sc(12) - Sc(130), by + Sc(9), Sc(130), Sc(36));
            btnUninstall.Zoom = S; btnUninstall.Font = fBtn; btnUninstall.SetBounds(m, by + Sc(9), Sc(130), Sc(36));
            btnLog1.Zoom = S; btnLog1.Font = fBtn; btnLog1.SetBounds(m + Sc(142), by + Sc(9), Sc(130), Sc(36));
            // run page
            stage.SetBounds(m, Sc(12), cw, Sc(64));
            bar.SetBounds(m, Sc(82), cw, Sc(40));
            steps.SetBounds(m, Sc(134), cw, Sc(5 * 38));
            banner.SetBounds(m, Sc(334), cw, Sc(80));
            btnPlay.Zoom = S; btnPlay.Font = fBtnBig; btnPlay.SetBounds(pw - m - Sc(230), by, Sc(230), Sc(54));
            int bx = m;
            foreach (var b in new[] { btnRetry, btnStop, btnBack, btnLog })
            {
                b.Zoom = S; b.Font = fBtn;
                if (!b.Visible && b != btnLog) { b.SetBounds(bx, by + Sc(9), Sc(150), Sc(36)); continue; }
                b.SetBounds(bx, by + Sc(9), b == btnBack ? Sc(160) : Sc(140), Sc(36));
                bx += b.Width + Sc(12);
            }
            overlay.SetBounds(0, 0, Width, Height);
            LayoutOverlay();
            ResumeLayout();
            Invalidate(true);
        }

        protected override void OnPaintBackground(PaintEventArgs e)
        {
            using (var b = new LinearGradientBrush(ClientRectangle, Theme.BgTop, Theme.BgBot, 90f)) e.Graphics.FillRectangle(b, ClientRectangle);
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            using (var pen = new Pen(Theme.Edge)) e.Graphics.DrawRectangle(pen, 0, 0, Width - 1, Height - 1);
        }

        // ------------------------------------------------------------- drawing
        void DrawHeader(Graphics g, Painted p)
        {
            using (var b = new LinearGradientBrush(new Rectangle(0, 0, p.Width, p.Height + 1), Theme.BgTop, Color.FromArgb(17, 22, 30), 90f)) g.FillRectangle(b, p.ClientRectangle);
            int m = Sc(32);
            using (var mark = Theme.Mark(Sc(44))) g.DrawImage(mark, m, Sc(20));
            int tx = m + Sc(58);
            TextRenderer.DrawText(g, "LOST PLANET COMBINED", fTitle, new Point(tx - Sc(3), Sc(16)), Theme.Ice, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            string sub = mode == Mode.Setup ? "SETUP" : mode == Mode.Uninstalling ? "UNINSTALL" : "INSTALLING";
            if (mode == Mode.Done) sub = "INSTALLED";
            if (mode == Mode.Failed) sub = "SETUP";
            TextRenderer.DrawText(g, Spaced(sub), fSub, new Point(tx, Sc(56)), Theme.OrangeText, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            using (var b = new SolidBrush(Theme.Orange)) g.FillRectangle(b, tx, Sc(76), Sc(56), Math.Max(2, Sc(3)));
            using (var pen = new Pen(Color.FromArgb(40, 50, 62))) g.DrawLine(pen, 0, p.Height - 1, p.Width, p.Height - 1);
            using (var pen = new Pen(Theme.Edge)) { g.DrawLine(pen, 0, 0, p.Width, 0); g.DrawLine(pen, 0, 0, 0, p.Height); g.DrawLine(pen, p.Width - 1, 0, p.Width - 1, p.Height); }
        }
        static string Spaced(string s) { var sb = new StringBuilder(); foreach (char c in s) { if (sb.Length > 0) sb.Append(' '); sb.Append(c); } return sb.ToString(); }

        void DrawRowLabel(Graphics g, Painted p, Row r)
        {
            var sz = TextRenderer.MeasureText(g, r.Title, fHead, Size.Empty, TextFormatFlags.NoPadding);
            TextRenderer.DrawText(g, r.Title, fHead, new Point(0, Sc(2)), Theme.Ice, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            TextRenderer.DrawText(g, r.Hint, fSmall, new Point(sz.Width + Sc(10), Sc(3)), Theme.Muted, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
        }

        void DrawIcon(Graphics g, int kind, float x, float y, float d)
        {
            // 0 = check, 1 = problem, 2 = checking, 3 = current (arrow), 4 = pending
            var rc = new RectangleF(x, y, d, d);
            if (kind == 0)
            {
                using (var b = new SolidBrush(Theme.Ok)) g.FillEllipse(b, rc);
                using (var pen = new Pen(Theme.BgBot, Math.Max(1.6f, d * 0.14f))) g.DrawLines(pen, new[] { new PointF(x + d * 0.26f, y + d * 0.52f), new PointF(x + d * 0.43f, y + d * 0.70f), new PointF(x + d * 0.75f, y + d * 0.32f) });
            }
            else if (kind == 1)
            {
                using (var b = new SolidBrush(Theme.Bad)) g.FillEllipse(b, rc);
                using (var pen = new Pen(Theme.BgBot, Math.Max(1.6f, d * 0.14f))) { g.DrawLine(pen, x + d * 0.32f, y + d * 0.32f, x + d * 0.68f, y + d * 0.68f); g.DrawLine(pen, x + d * 0.68f, y + d * 0.32f, x + d * 0.32f, y + d * 0.68f); }
            }
            else if (kind == 2)
            {
                using (var pen = new Pen(Theme.Muted, Math.Max(1.4f, d * 0.12f))) g.DrawArc(pen, x + 1, y + 1, d - 2, d - 2, (Environment.TickCount / 3) % 360, 270);
            }
            else if (kind == 3)
            {
                using (var b = new SolidBrush(Theme.Orange)) g.FillEllipse(b, rc);
                using (var b = new SolidBrush(Theme.BgBot)) g.FillPolygon(b, new[] { new PointF(x + d * 0.38f, y + d * 0.28f), new PointF(x + d * 0.74f, y + d * 0.5f), new PointF(x + d * 0.38f, y + d * 0.72f) });
            }
            else
            {
                using (var pen = new Pen(Theme.Edge, Math.Max(1.4f, d * 0.1f))) g.DrawEllipse(pen, x + 1, y + 1, d - 2, d - 2);
            }
        }

        void DrawRowStatus(Graphics g, Painted p, Row r)
        {
            float d = Sc(18);
            if (r.Checking || (detecting && !r.Ok && r.Problem == null))
            {
                DrawIcon(g, 2, 0, Sc(2), d);
                TextRenderer.DrawText(g, "Checking...", fBody, new Point(Sc(26), Sc(1)), Theme.Muted, TextFormatFlags.NoPadding);
                return;
            }
            if (r.Ok)
            {
                DrawIcon(g, 0, 0, Sc(2), d);
                TextRenderer.DrawText(g, r.Note ?? "Ready", fBody, new Rectangle(Sc(26), Sc(1), p.Width - Sc(26), p.Height), Theme.Ok, TextFormatFlags.NoPadding | TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis);
                return;
            }
            if (r.Problem == null) return;
            DrawIcon(g, 1, 0, Sc(2), d);
            var rc = new Rectangle(Sc(26), Sc(1), p.Width - Sc(26), Sc(20));
            TextRenderer.DrawText(g, r.Problem, fBody, rc, Theme.Bad, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            if (!string.IsNullOrEmpty(r.Fix))
                TextRenderer.DrawText(g, r.Fix, fSmall, new Rectangle(Sc(26), Sc(20), p.Width - Sc(26), Sc(18)), Theme.IceDim, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        static string Gb(double b) { return (b / (1024.0 * 1024 * 1024)).ToString("0.0", CultureInfo.InvariantCulture) + " GB"; }
        static string Mins(double m)
        {
            if (m < 1.5) return "about 1 min";
            if (m < 90) return "about " + Math.Ceiling(m).ToString(CultureInfo.InvariantCulture) + " min";
            double h = m / 60.0;
            return "about " + h.ToString("0.0", CultureInfo.InvariantCulture) + " hours";
        }

        void DrawSpace(Graphics g, Painted p)
        {
            if (det == null) { if (detError != null) TextRenderer.DrawText(g, "Setup could not check the folders: " + detError, fSmall, p.ClientRectangle, Theme.Bad, TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix); return; }
            double need = J.D(det, "target", "needBytes"), free = J.D(det, "target", "freeBytes"), lp2 = J.D(det, "target", "lp2Bytes");
            string drive = J.S(det, "target", "drive") ?? "";
            var done = J.L(det, "target", "done");
            string l1, l2;
            Color c1 = Theme.IceDim;
            if (done.Contains("lp1") && done.Contains("finish"))
            {
                l1 = "Lost Planet Combined is installed in this folder. INSTALL again refreshes our files.";
                l2 = "Uninstall removes the install folder only; your Lost Planet 1 and 2 folders stay as they are.";
                c1 = Theme.Ok;
            }
            else
            {
                if (done.Contains("copy")) l1 = "A previous install stopped here; it continues where it stopped.";
                else if (free >= 0 && lp2 > 0) { l1 = "Needs about " + Gb(need) + " on " + drive + "  (" + Gb(free) + " free)."; if (free < need) c1 = Theme.Bad; }
                else l1 = "Needs about 22 GB of free space.";
                double copyMin = lp2 / (120.0 * 1024 * 1024) / 60.0;
                if (done.Contains("copy")) copyMin = 0;
                l2 = (copyMin > 0 ? Mins(copyMin).Substring(0, 1).ToUpperInvariant() + Mins(copyMin).Substring(1) + " to copy, then " : "") + (copyMin > 0 ? "15" : "About 15") + " to 45 min to convert Lost Planet 1; Missions 0 and 1 are playable after 5 to 10.";
            }
            TextRenderer.DrawText(g, l1, fBody, new Rectangle(0, 0, p.Width, Sc(20)), c1, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);
            TextRenderer.DrawText(g, l2, fSmall, new Rectangle(0, Sc(22), p.Width, Sc(20)), Theme.Muted, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);
        }

        // where the install is: current step index (0..4), its inner fraction, the overall fraction
        int CurStep(out double inner)
        {
            inner = 0;
            string s = J.S(st, "step") ?? "find";
            if (mode == Mode.Done || s == "done") { inner = 1; return 5; }
            int i = Array.IndexOf(StepIds, s);
            if (i < 0) return -1;   // find
            if (s == "copy") { double tot = J.D(st, "copyTotal"); if (tot > 0 && copyBytes >= 0) inner = Math.Min(1, copyBytes / tot); }
            if (s == "lp1") { double t = J.D(st, "build", "total"); if (t > 0) inner = J.D(st, "build", "done") / t; }
            return i;
        }
        double Overall()
        {
            double inner; int i = CurStep(out inner);
            if (i >= 5) return 1;
            if (i < 0) return 0.005;
            double f = 0;
            for (int k = 0; k < i; k++) f += StepWeight[k];
            return Math.Min(1, f + StepWeight[i] * inner);
        }
        string StageName(int i)
        {
            if (mode == Mode.Uninstalling) return "Removing the install folder";
            if (mode == Mode.Done) return J.S(st, "state") == "partial" ? "Installed, with a few parts missing" : "Installed. Every stage is converted.";
            if (mode == Mode.Failed) return stoppedSafely ? "Stopped safely" : "Setup stopped";
            if (mode == Mode.Stopping) return "Stopping safely...";
            if (i < 0) return "Checking the folders";
            if (i >= 5) return "Finishing";
            return new[] { "Copying Lost Planet 2", "Unwrapping the game program", "Adding our files", "Converting Lost Planet 1", "Setting up the launcher" }[i];
        }
        string LeftText(int i, out string detail)
        {
            detail = "";
            if (mode == Mode.Uninstalling) { detail = uninstallMsg ?? ""; return ""; }
            if (mode == Mode.Done) { detail = "Folder: " + target; return ""; }
            if (mode == Mode.Failed) { detail = "Nothing is lost: setup continues where it stopped next time."; return ""; }
            if (mode == Mode.Stopping) { detail = "The steps that are running finish first; next time setup continues from here."; return ""; }
            if (i == 0)
            {
                double tot = J.D(st, "copyTotal");
                if (tot <= 0 || copyBytes < 0) { detail = "Measuring..."; return ""; }
                detail = Gb(copyBytes) + " of " + Gb(tot) + " copied. Your Steam folder is only read.";
                double el = (DateTime.Now - copyT0).TotalSeconds;
                if (copyBytes0 >= 0 && el > 4 && copyBytes > copyBytes0)
                    return Mins((tot - copyBytes) / ((copyBytes - copyBytes0) / el) / 60.0) + " left";
                return "";
            }
            if (i == 3)
            {
                double done = J.D(st, "build", "done"), tot = J.D(st, "build", "total"), ml = J.D(st, "build", "minLeft");
                string line = J.S(st, "build", "line") ?? "";
                int k = line.IndexOf(']');
                if (k > 0) line = line.Substring(k + 1).Trim();
                var parts = line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                string what = parts.Length >= 2 ? parts[0] + " " + (parts[1] == "-" ? "" : parts[1]) : "";
                detail = tot > 0 ? "Part " + done + " of " + tot + (what.Length > 0 ? "  (last: " + what.Trim() + ")" : "") : "Starting the converter...";
                if (J.B(st, "m0m1")) detail = "Missions 0 and 1 are ready. " + detail;
                if (ml >= 0 && tot > 0) return Mins(ml) + " left";
                return tot > 0 ? "estimating time left..." : "";
            }
            if (i < 0) return "";
            detail = StepHints[i];
            return "";
        }

        void DrawStage(Graphics g, Painted p)
        {
            double inner; int i = CurStep(out inner);
            string detail;
            string left = LeftText(i, out detail);
            Color c = mode == Mode.Failed ? FailColor : mode == Mode.Done ? Theme.Ok : Theme.Ice;
            var lsz = left.Length > 0 ? TextRenderer.MeasureText(g, left, fBig, Size.Empty, TextFormatFlags.NoPadding) : Size.Empty;
            TextRenderer.DrawText(g, StageName(i), fStage, new Rectangle(0, 0, p.Width - lsz.Width - Sc(16), Sc(32)), c, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            if (left.Length > 0) TextRenderer.DrawText(g, left, fBig, new Point(p.Width - lsz.Width, Sc(4)), Theme.OrangeText, TextFormatFlags.NoPadding);
            TextRenderer.DrawText(g, detail, fBody, new Rectangle(0, Sc(36), p.Width, Sc(22)), Theme.IceDim, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.PathEllipsis | TextFormatFlags.NoPrefix);
        }

        void DrawBar(Graphics g, Painted p)
        {
            double f = mode == Mode.Uninstalling ? 0 : Overall();
            var r = new RectangleF(0, Sc(4), p.Width - 1, Sc(14));
            using (var path = Theme.Round(r, Sc(3)))
            {
                using (var b = new SolidBrush(Theme.Field)) g.FillPath(b, path);
                using (var pen = new Pen(Theme.Edge)) g.DrawPath(pen, path);
            }
            if (f > 0)
            {
                var fr = new RectangleF(r.X + 2, r.Y + 2, (float)((r.Width - 4) * f), r.Height - 4);
                if (fr.Width > 2)
                {
                    Color c0 = mode == Mode.Failed ? FailColor : mode == Mode.Done ? Theme.Ok : Theme.OrangeDark;
                    Color c1 = mode == Mode.Failed ? FailColor : mode == Mode.Done ? Theme.Ok : Theme.Orange;
                    using (var b = new LinearGradientBrush(new RectangleF(fr.X, fr.Y, Math.Max(fr.Width, 1), fr.Height), c0, c1, 0f))
                    using (var path = Theme.Round(fr, Sc(2))) g.FillPath(b, path);
                }
            }
            string pct = (f * 100).ToString("0", CultureInfo.InvariantCulture) + " %";
            string when = runStart == DateTime.MinValue ? "" : "   ·   started " + runStart.ToString("HH:mm", CultureInfo.InvariantCulture);
            if (mode != Mode.Uninstalling)
                TextRenderer.DrawText(g, "Overall " + pct + when, fSmall, new Point(0, Sc(22)), Theme.Muted, TextFormatFlags.NoPadding);
        }

        void DrawSteps(Graphics g, Painted p)
        {
            double inner; int cur = CurStep(out inner);
            bool play = J.B(st, "play");
            for (int i = 0; i < 5; i++)
            {
                int y = Sc(i * 38);
                int kind;
                bool doneStep = i < cur || cur >= 5 || (i == 4 && play && cur == 3);
                if (doneStep) kind = 0;
                else if (i == cur) kind = mode == Mode.Failed && !stoppedSafely ? 1 : 3;
                else kind = 4;
                if (i == cur && kind == 3)
                    using (var b = new SolidBrush(Color.FromArgb(28, 36, 47))) g.FillRectangle(b, 0, y, p.Width, Sc(34));
                if (i == cur && kind == 3)
                    using (var b = new SolidBrush(Theme.Orange)) g.FillRectangle(b, 0, y, Sc(3), Sc(34));
                DrawIcon(g, kind, Sc(12), y + Sc(8), Sc(18));
                Color c = kind == 4 ? Theme.Muted : kind == 1 ? Theme.Bad : Theme.Ice;
                var nsz = TextRenderer.MeasureText(g, StepNames[i], fBody, Size.Empty, TextFormatFlags.NoPadding);
                TextRenderer.DrawText(g, StepNames[i], fBody, new Point(Sc(42), y + Sc(7)), c, TextFormatFlags.NoPadding);
                string hint = StepHints[i];
                if (i == 3 && kind == 4) hint = "about 15 to 45 min; " + hint;
                if (i == 4 && play && cur == 3) hint = "done early: you can play while the rest converts";
                TextRenderer.DrawText(g, hint, fSmall, new Rectangle(Sc(42) + nsz.Width + Sc(12), y + Sc(9), p.Width - nsz.Width - Sc(60), Sc(20)), Theme.Muted, TextFormatFlags.NoPadding | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);
            }
        }

        void DrawBanner(Graphics g, Painted p)
        {
            string t1 = null, t2 = null; Color accent = Theme.Orange;
            if (mode == Mode.Failed)
            {
                t1 = failWhat ?? "Setup stopped."; t2 = failFix ?? ""; accent = FailColor;
            }
            else if (mode == Mode.Uninstalling)
            {
                t1 = "Removing " + target; t2 = "Your Lost Planet 1 and 2 folders are not touched."; accent = Theme.Warn;
            }
            else if (mode == Mode.Done)
            {
                if (J.S(st, "state") == "partial") { t1 = J.S(st, "error", "what"); t2 = J.S(st, "error", "fix"); accent = Theme.Warn; }
                else { t1 = "Everything is converted. Press PLAY, or use the 'Lost Planet Combined' shortcut."; t2 = "README.md in the kit: how to play, the dev keys and how to send feedback."; accent = Theme.Ok; }
            }
            else if (J.B(st, "play") && J.B(st, "m0m1"))
            {
                t1 = "Missions 0 and 1 are ready; the rest keeps converting.";
                t2 = "Press PLAY to start. Stages still converting are greyed out in the campaign menu.";
                accent = Theme.Ok;
            }
            else if (mode == Mode.Running)
            {
                t1 = "You can leave this running. Closing the window asks whether to keep converting in the tray.";
                t2 = "PLAY lights up as soon as Missions 0 and 1 are ready.";
                accent = Theme.Edge;
            }
            if (t1 == null) return;
            var r = new RectangleF(0, 0, p.Width - 1, p.Height - 1);
            using (var path = Theme.Round(r, Sc(4)))
            {
                using (var b = new SolidBrush(Theme.Panel)) g.FillPath(b, path);
                using (var pen = new Pen(Color.FromArgb(50, 62, 76))) g.DrawPath(pen, path);
            }
            using (var b = new SolidBrush(accent)) g.FillRectangle(b, 0, 0, Sc(4), p.Height);
            TextRenderer.DrawText(g, t1, fHead, new Rectangle(Sc(18), Sc(12), p.Width - Sc(30), Sc(40)), mode == Mode.Failed ? FailColor : Theme.Ice, TextFormatFlags.NoPadding | TextFormatFlags.WordBreak | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            var h1 = TextRenderer.MeasureText(g, t1, fHead, new Size(p.Width - Sc(30), Sc(40)), TextFormatFlags.NoPadding | TextFormatFlags.WordBreak).Height;
            TextRenderer.DrawText(g, t2 ?? "", fSmall, new Rectangle(Sc(18), Sc(16) + Math.Min(h1, Sc(40)), p.Width - Sc(30), p.Height - Sc(20) - Math.Min(h1, Sc(40))), Theme.IceDim, TextFormatFlags.NoPadding | TextFormatFlags.WordBreak | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        }

        // ------------------------------------------------------------- overlay dialog (inside the window: no extra windows)
        void ShowOverlay(string title, string body, Action cancel, params object[] buttons)   // label, Action, primary(bool) ...
        {
            if (ovBack != null) ovBack.Dispose();
            overlay.Visible = false;
            ovBack = new Bitmap(Width, Height);
            DrawToBitmap(ovBack, new Rectangle(0, 0, Width, Height));
            using (var g = Graphics.FromImage(ovBack)) using (var b = new SolidBrush(Color.FromArgb(200, 6, 9, 13))) g.FillRectangle(b, 0, 0, Width, Height);
            ovTitle = title; ovBody = body; ovCancel = cancel;
            foreach (var b in ovButtons) { overlay.Controls.Remove(b); b.Dispose(); }
            ovButtons.Clear();
            for (int i = 0; i + 2 < buttons.Length; i += 3)
            {
                var act = (Action)buttons[i + 1];
                var b = new LpButton { Text = (string)buttons[i], Primary = (bool)buttons[i + 2], TabIndex = i };
                b.Click += delegate { HideOverlay(); act(); };
                ovButtons.Add(b); overlay.Controls.Add(b);
            }
            LayoutOverlay();
            overlay.Visible = true; overlay.BringToFront();
            var def = ovButtons.Find(x => x.Primary) ?? (ovButtons.Count > 0 ? ovButtons[0] : null);   // Enter = the safe choice
            if (def != null) def.Focus();
        }
        void HideOverlay() { overlay.Visible = false; ovCancel = null; }
        Rectangle OverlayBox() { int w = Sc(560), h = Sc(250); return new Rectangle((Width - w) / 2, (Height - h) / 2, w, h); }
        void LayoutOverlay()
        {
            var box = OverlayBox();
            ovText.SetBounds(box.X + Sc(24), box.Y + Sc(20), box.Width - Sc(48), box.Height - Sc(96));
            int n = ovButtons.Count, bh = Sc(38), gap = Sc(10);
            int x = box.Right - Sc(24);
            for (int i = n - 1; i >= 0; i--)
            {
                var b = ovButtons[i];
                b.Zoom = S; b.Font = fBtn;
                int w = TextRenderer.MeasureText(b.Text, fBtn).Width + Sc(36);
                x -= w;
                b.SetBounds(x, box.Bottom - Sc(22) - bh, w, bh);
                x -= gap;
            }
        }
        void DrawOverlay(object sender, PaintEventArgs e)
        {
            var g = e.Graphics;
            if (ovBack != null) g.DrawImage(ovBack, 0, 0);
            var box = OverlayBox();
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using (var path = Theme.Round(box, Sc(5)))
            {
                using (var b = new SolidBrush(Theme.Panel)) g.FillPath(b, path);
                using (var pen = new Pen(Theme.EdgeHi)) g.DrawPath(pen, path);
            }
            using (var b = new SolidBrush(Theme.Orange)) g.FillRectangle(b, box.X, box.Y + Sc(18), Sc(4), Sc(30));
        }
        void DrawOverlayText(Graphics g, Painted p)
        {
            TextRenderer.DrawText(g, ovTitle ?? "", fStage, new Point(0, 0), Theme.Ice, TextFormatFlags.NoPadding | TextFormatFlags.NoPrefix);
            TextRenderer.DrawText(g, ovBody ?? "", fBody, new Rectangle(0, Sc(40), p.Width, p.Height - Sc(40)), Theme.IceDim, TextFormatFlags.NoPadding | TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix);
        }

        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            if (keyData == Keys.Escape && overlay.Visible) { var c = ovCancel; HideOverlay(); if (c != null) c(); return true; }
            if (keyData == Keys.Escape && !overlay.Visible && mode == Mode.Setup) { Close(); return true; }
            if (overlay.Visible && (keyData == Keys.Left || keyData == Keys.Right))
            {
                int i = ovButtons.FindIndex(b => b.Focused);
                i = (i + (keyData == Keys.Right ? 1 : ovButtons.Count - 1)) % Math.Max(1, ovButtons.Count);
                if (ovButtons.Count > 0) ovButtons[i].Focus();
                return true;
            }
            return base.ProcessCmdKey(ref msg, keyData);
        }

        // ------------------------------------------------------------- detection (Setup.ps1 -Detect)
        protected override void OnShown(EventArgs e)
        {
            base.OnShown(e);
            SetRowText(rows[0], opt.Lp2); SetRowText(rows[1], opt.Lp1); SetRowText(rows[2], opt.Target);
            StartDetect();
            UpdateButtons();
            if (opt.Script != null) new Scripter(this, opt.Script).Start();
        }

        void StartDetect()
        {
            int seq = ++detSeq;
            detecting = true;
            string lp2 = rows[0].Path.Box.Text.Trim(), lp1 = rows[1].Path.Box.Text.Trim(), tg = rows[2].Path.Box.Text.Trim();
            foreach (var r in rows) r.Checking = true;
            InvalidateRows();
            UpdateButtons();
            ThreadPool.QueueUserWorkItem(delegate
            {
                string err;
                var d = Engine.Detect(lp2, lp1, tg, opt.NoSteam, out err);
                try { BeginInvoke((Action)delegate { if (seq == detSeq) DetectDone(d, err); }); } catch (InvalidOperationException) { }
            });
        }

        void DetectDone(Dictionary<string, object> d, string err)
        {
            detecting = false;
            det = d; detError = err;
            foreach (var r in rows) r.Checking = false;
            if (d != null)
            {
                foreach (var r in rows)
                {
                    var o = J.Get(d, r.Key);
                    if (!r.Path.Box.Focused || string.IsNullOrEmpty(r.Path.Box.Text)) SetRowText(r, J.S(o, "path"));
                    r.Ok = J.B(o, "ok"); r.Problem = J.S(o, "problem"); r.Fix = J.S(o, "fix"); r.Note = null;
                }
                // plain-words notes for the good rows
                if (rows[0].Ok) rows[0].Note = J.B(d, "lp2", "found") ? "Found in your Steam library. Steam version: OK." : "Steam version: OK.";
                if (rows[1].Ok)
                {
                    string v = J.S(d, "lp1", "version") ?? "";
                    rows[1].Note = (J.B(d, "lp1", "found") ? "Found in your Steam library. " : "") + (v == "steam" ? "Steam version: OK." : "Version: " + v + " (only the Steam version is tested; it is tried anyway).");
                    var om = J.L(d, "lp1", "optionalMissing");
                    if (om.Count > 0) rows[1].Note += " " + om.Count + " optional file(s) missing: those cut-scenes / music are left out.";
                }
                if (rows[2].Ok)
                {
                    var done = J.L(d, "target", "done");
                    rows[2].Note = done.Contains("lp1") && done.Contains("finish") ? "Lost Planet Combined is installed here."
                                 : J.B(d, "target", "resume") ? "A previous install is here: setup continues it (" + (done.Count == 0 ? "nothing finished yet" : "done: " + string.Join(", ", done.ToArray())) + ")."
                                 : J.B(d, "target", "exists") ? "Setup installs into this folder." : "Setup makes this folder.";
                }
                target = J.S(d, "target", "path");
            }
            else
            {
                foreach (var r in rows) { r.Ok = false; r.Problem = null; }
                rows[0].Problem = "Setup could not check the folders.";
                rows[0].Fix = err ?? "";
            }
            InvalidateRows();
            UpdateButtons();
            // reopened while setup still runs (window closed from the tray, or crashed): show its progress
            if (mode == Mode.Setup && target != null && !attachTried) { attachTried = true; TryAttach(); }
        }
        bool attachTried;

        void InvalidateRows() { foreach (var r in rows) r.Status.Invalidate(); space.Invalidate(); }

        void BrowseRow(Row r)
        {
            string start = r.Path.Box.Text.Trim();
            if (start.Length == 0 && r.Key == "target") start = Path.GetDirectoryName(Engine.Kit);
            string p = Picker.Pick(this, r.PickTitle, start);
            if (p == null) return;
            SetPath(r.Key, p);
        }
        public void SetPath(string key, string p)
        {
            foreach (var r in rows) if (r.Key == key) SetRowText(r, p);
            StartDetect();
        }

        // a row being typed into counts as not checked yet (Enter in a path field must re-check, not install)
        bool AllOk { get { return det != null && !detecting && rows[0].Ok && rows[1].Ok && rows[2].Ok && !rows[0].Checking && !rows[1].Checking && !rows[2].Checking; } }
        bool Installed { get { var d = J.L(det, "target", "done"); return d.Contains("lp1") && d.Contains("finish"); } }
        bool CanPlay { get { return det != null && J.B(det, "target", "launcher") && (J.B(det, "target", "m0m1") || J.L(det, "target", "done").Contains("lp1")); } }

        void UpdateButtons()
        {
            var done = J.L(det, "target", "done");
            btnInstall.Text = Installed ? "INSTALL AGAIN" : J.B(det, "target", "resume") && done.Count > 0 ? "CONTINUE" : "INSTALL";
            btnInstall.Enabled = AllOk && mode == Mode.Setup;
            AcceptButton = btnInstall.Enabled ? btnInstall : null;
            btnPlay1.Visible = CanPlay;
            btnUninstall.Enabled = det != null && J.B(det, "target", "resume") && J.B(det, "target", "exists");
            btnLog1.Enabled = target != null && File.Exists(Path.Combine(target, @"setup\setup.log"));
            bool running = mode == Mode.Running;
            btnStop.Visible = running || mode == Mode.Stopping;
            btnStop.Enabled = running;
            btnBack.Visible = mode == Mode.Failed || mode == Mode.Done;
            btnRetry.Visible = mode == Mode.Failed;
            btnRetry.Text = stoppedSafely ? "&Continue" : "&Try again";
            btnPlay.Enabled = (mode == Mode.Running || mode == Mode.Done || mode == Mode.Stopping) && J.B(st, "play");
            if (mode == Mode.Done && J.B(st, "play")) btnPlay.Enabled = true;
            btnPlay.Visible = mode != Mode.Uninstalling;
            btnLog.Visible = mode != Mode.Uninstalling;
            if (tray != null && tray.ContextMenuStrip != null) tray.ContextMenuStrip.Items[1].Enabled = btnPlay.Enabled;
            DoLayoutAll();
        }

        // ------------------------------------------------------------- run Setup.ps1
        void StartInstall()
        {
            if (!AllOk && mode == Mode.Setup) return;
            target = J.S(det, "target", "path");
            game = Path.Combine(target, "game");
            string setupDir = Path.Combine(target, "setup");
            try { File.Delete(Path.Combine(setupDir, "STOP")); } catch { }
            var a = new List<string> { "-Yes", "-Target", target, "-LP2", J.S(det, "lp2", "path"), "-LP1", J.S(det, "lp1", "path") };
            if (opt.NoShortcut) a.Add("-NoShortcut");
            lock (outLock) outLines.Clear();
            st = null; failWhat = failFix = null; exitCode = int.MinValue;
            copyBytes = copyBytes0 = -1;
            try
            {
                child = new Process { StartInfo = Engine.Info(a), EnableRaisingEvents = true };
                child.OutputDataReceived += OnOut; child.ErrorDataReceived += OnOut;
                child.Start();
                child.StandardInput.Close();
                child.BeginOutputReadLine(); child.BeginErrorReadLine();
                childPid = child.Id; attached = false;
            }
            catch (Exception e) { Fail("Setup could not start PowerShell: " + e.Message, "PowerShell is part of Windows; if it is blocked on this PC, run Setup.bat instead."); return; }
            runStart = DateTime.Now;
            EnterRun(Mode.Running);
        }

        void OnOut(object s, DataReceivedEventArgs e)
        {
            if (e.Data == null) return;
            lock (outLock) { outLines.Add(e.Data); if (outLines.Count > 400) outLines.RemoveRange(0, 100); }
        }

        void TryAttach()
        {
            string sp = Path.Combine(target, @"setup\status.json");
            var s = ReadStatus(sp);
            if (s == null || J.S(s, "state") != "running") return;
            int pid = (int)J.D(s, "pid");
            try
            {
                var p = Process.GetProcessById(pid);
                if (p.HasExited || p.ProcessName.IndexOf("powershell", StringComparison.OrdinalIgnoreCase) < 0) return;
                child = p; childPid = pid; attached = true;
            }
            catch { return; }
            game = J.S(s, "game") ?? Path.Combine(target, "game");
            st = s;
            DateTime t0;
            runStart = DateTime.TryParseExact(J.S(s, "started") ?? "", "yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture, DateTimeStyles.None, out t0) ? t0 : DateTime.Now;
            EnterRun(Mode.Running);
        }

        void EnterRun(Mode m)
        {
            mode = m;
            pageSetup.Visible = false; pageRun.Visible = true;
            header.Invalidate();
            UpdateButtons();
            if (btnPlay.Enabled) btnPlay.Focus(); else if (btnStop.Visible) btnStop.Focus(); else btnLog.Focus();
            poll.Start();
            if (copyTimer == null) copyTimer = new System.Threading.Timer(delegate { MeasureCopy(); }, null, 1000, 2000);
            Poll();
        }

        void BackToSetup()
        {
            poll.Stop();
            mode = Mode.Setup;
            pageRun.Visible = false; pageSetup.Visible = true;
            header.Invalidate();
            attachTried = true;
            StartDetect();
        }

        static Dictionary<string, object> ReadStatus(string p)
        {
            for (int i = 0; i < 3; i++)
            {
                try
                {
                    if (!File.Exists(p)) return null;
                    using (var fs = new FileStream(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var rd = new StreamReader(fs, Encoding.UTF8)) return J.Parse(rd.ReadToEnd());
                }
                catch (IOException) { Thread.Sleep(30); }
                catch (UnauthorizedAccessException) { Thread.Sleep(30); }
            }
            return null;
        }

        volatile bool measuring;
        void MeasureCopy()
        {
            if (measuring || game == null || J.S(st, "step") != "copy") return;
            measuring = true;
            try
            {
                long n = 0;
                if (Directory.Exists(game))
                    foreach (var f in new DirectoryInfo(game).EnumerateFiles("*", SearchOption.AllDirectories)) { try { n += f.Length; } catch { } }
                if (copyBytes0 < 0) { copyBytes0 = n; copyT0 = DateTime.Now; }
                copyBytes = n;
            }
            catch { }
            finally { measuring = false; }
        }

        void Poll()
        {
            if (mode != Mode.Running && mode != Mode.Stopping) { poll.Stop(); return; }
            var s = ReadStatus(Path.Combine(target, @"setup\status.json"));
            if (s != null && (int)J.D(s, "pid") == childPid)
            {
                bool wasPlay = J.B(st, "play") && J.B(st, "m0m1");
                st = s;
                if (!wasPlay && J.B(st, "play") && J.B(st, "m0m1") && J.S(st, "state") == "running")
                    Notify("Missions 0 and 1 are ready", "Press PLAY. The rest keeps converting.");
            }
            bool exited;
            try { exited = child == null || child.HasExited; } catch { exited = true; }
            if (exited)
            {
                if (!attached && child != null) { try { child.WaitForExit(2000); exitCode = child.ExitCode; } catch { } }
                s = ReadStatus(Path.Combine(target, @"setup\status.json"));
                if (s != null && (int)J.D(s, "pid") == childPid) st = s;
                Finished();
                return;
            }
            stage.Invalidate(); bar.Invalidate(); steps.Invalidate(); banner.Invalidate();
            UpdateButtonsLight();
            if (tray != null) tray.Text = TrayText();
        }

        void UpdateButtonsLight()
        {
            bool p = J.B(st, "play");
            if (btnPlay.Enabled != p) { UpdateButtons(); if (p && !inTray && !overlay.Visible) btnPlay.Focus(); }
        }

        string TrayText()
        {
            double inner; int i = CurStep(out inner);
            string t = "Lost Planet Combined: " + StageName(i) + " " + (Overall() * 100).ToString("0", CultureInfo.InvariantCulture) + " %";
            return t.Length > 63 ? t.Substring(0, 63) : t;
        }

        void Finished()
        {
            poll.Stop();
            string state = J.S(st, "state");
            bool wasStopping = mode == Mode.Stopping;
            if (state == "done" || state == "partial")
            {
                mode = Mode.Done;
                Notify("Lost Planet Combined is installed", state == "partial" ? "A few parts failed: open setup to see which." : "Every stage is converted.");
            }
            else if (state == "stopped" || (wasStopping && exitCode == 3))
            {
                if (wasStopping && closeAfterStop) { forceClose = true; Close(); return; }
                stoppedSafely = true;
                Fail("Setup stopped safely. Nothing is lost.", "Press Continue (now, or the next time you open Setup) to pick up where it stopped.");
                return;
            }
            else if (state == "failed")
            {
                Fail(J.S(st, "error", "what") ?? "Setup stopped.", J.S(st, "error", "fix"));
                return;
            }
            else
            {
                string last = "";
                lock (outLock) for (int i = outLines.Count - 1; i >= 0 && last.Length == 0; i--) if (outLines[i].Trim().Length > 0) last = outLines[i].Trim();
                if (wasStopping && closeAfterStop) { forceClose = true; Close(); return; }
                Fail("Setup ended unexpectedly" + (exitCode != int.MinValue ? " (exit code " + exitCode + ")" : "") + (last.Length > 0 ? ": " + last : "."),
                     "Install again: setup continues where it stopped. If it happens again, send us the setup log (Open log).");
                return;
            }
            header.Invalidate();
            UpdateButtons();
            Invalidate(true);
            if (inTray) ShowFromTray();
            btnPlay.Focus();
        }

        void Fail(string what, string fix)
        {
            poll.Stop();
            failWhat = what; failFix = fix;
            if (!what.StartsWith("Setup stopped safely")) stoppedSafely = false;
            mode = Mode.Failed;
            pageSetup.Visible = false; pageRun.Visible = true;
            header.Invalidate();
            UpdateButtons();
            Invalidate(true);
            if (inTray) ShowFromTray();
            Notify("Lost Planet Combined setup stopped", what);
            btnRetry.Focus();
        }

        // ------------------------------------------------------------- buttons
        void Play()
        {
            string exe = Path.Combine(target ?? "", "LostPlanetCombined.exe");
            if (!File.Exists(exe)) { ShowOverlay("Not ready yet", "The launcher isn't in the install folder yet (" + exe + ").", null, "OK", (Action)delegate { }, true); return; }
            if (opt.Script != null) { Scripter.Log("PLAY would start " + exe + " (not started in a test)"); return; }
            try { Process.Start(new ProcessStartInfo(exe) { WorkingDirectory = target, UseShellExecute = true }); }
            catch (Exception e) { ShowOverlay("The game didn't start", e.Message, null, "OK", (Action)delegate { }, true); }
        }

        void OpenLog()
        {
            if (target == null) return;
            string log = Path.Combine(target, @"setup\setup.log");
            string what = File.Exists(log) ? log : Directory.Exists(Path.Combine(target, "setup")) ? Path.Combine(target, "setup") : null;
            if (what == null) { ShowOverlay("No log yet", "Setup hasn't written a log in " + target + " yet.", null, "OK", (Action)delegate { }, true); return; }
            if (opt.Script != null) { Scripter.Log("Open log would open " + what); return; }
            try { Process.Start(new ProcessStartInfo(what) { UseShellExecute = true }); }
            catch { try { Process.Start("notepad.exe", Engine.Q(what)); } catch { } }
        }

        void AskStop()
        {
            ShowOverlay("Stop setup safely?",
                "Setup finishes the parts it is working on, then stops. Nothing is lost: the next time you open Setup it continues where it stopped.",
                null, "Stop safely", (Action)StopSafely, false, "Keep going", (Action)delegate { }, true);
        }
        public void StopSafely()
        {
            if (mode != Mode.Running) return;
            try
            {
                Directory.CreateDirectory(Path.Combine(target, "setup"));
                File.WriteAllText(Path.Combine(target, @"setup\STOP"), "stop requested by the installer window " + DateTime.Now.ToString("s", CultureInfo.InvariantCulture));
            }
            catch (Exception e) { ShowOverlay("Couldn't stop", e.Message, null, "OK", (Action)delegate { }, true); return; }
            mode = Mode.Stopping;
            UpdateButtons();
            Invalidate(true);
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (!forceClose && (mode == Mode.Running || mode == Mode.Stopping) && e.CloseReason != CloseReason.WindowsShutDown)
            {
                e.Cancel = true;
                if (inTray) ShowFromTray();
                if (mode == Mode.Stopping) { ShowOverlay("Stopping...", "Setup is finishing the parts it is working on; this window closes by itself when it has stopped.", null, "OK", (Action)delegate { }, true); return; }
                ShowOverlay("Keep converting?",
                    (J.B(st, "play") ? "Missions 0 and 1 are ready to play. " : "") + "Setup can keep converting with this window tucked into the tray (next to the clock), or stop safely and continue the next time you open it.",
                    null,
                    "Keep converting in the tray", (Action)GoToTray, true,
                    "Stop safely", (Action)delegate { closeAfterStop = true; StopSafely(); }, false,
                    "Cancel", (Action)delegate { }, false);
                return;
            }
            if (mode == Mode.Uninstalling && !forceClose) { e.Cancel = true; return; }
            if (tray != null) { tray.Visible = false; tray.Dispose(); tray = null; }
            if (copyTimer != null) copyTimer.Dispose();
            base.OnFormClosing(e);
        }

        void MinimizeOrTray()
        {
            if (mode == Mode.Running) GoToTray(); else WindowState = FormWindowState.Minimized;
        }

        // ------------------------------------------------------------- tray
        public void GoToTray()
        {
            if (tray == null)
            {
                tray = new NotifyIcon { Icon = appIcon, Text = "Lost Planet Combined setup" };
                var menu = new ContextMenuStrip();
                menu.Items.Add("Open setup", null, delegate { ShowFromTray(); });
                menu.Items.Add("Play", null, delegate { Play(); });
                menu.Items.Add("Stop safely and close", null, delegate { ShowFromTray(); closeAfterStop = true; StopSafely(); });
                tray.ContextMenuStrip = menu;
                tray.DoubleClick += delegate { ShowFromTray(); };
                tray.BalloonTipClicked += delegate { ShowFromTray(); };
            }
            tray.ContextMenuStrip.Items[1].Enabled = btnPlay.Enabled;
            tray.Text = TrayText();
            if (opt.Script == null) tray.Visible = true;
            inTray = true;
            Hide();
            if (!trayTold) { trayTold = true; Notify("Still converting", "Setup keeps working here. Double-click to open it."); }
        }
        void ShowFromTray()
        {
            inTray = false;
            if (tray != null) tray.Visible = false;
            Show();
            if (WindowState == FormWindowState.Minimized) WindowState = FormWindowState.Normal;
            if (opt.Script == null) Activate();
        }
        void Notify(string title, string text)
        {
            if (opt.Script != null) { Scripter.Log("notify: " + title + ": " + text); return; }
            if (tray != null && tray.Visible) tray.ShowBalloonTip(5000, title, text ?? "", ToolTipIcon.Info);
        }
        public bool InTray { get { return inTray; } }

        // ------------------------------------------------------------- uninstall: the install folder only
        string UninstallRefusal()
        {
            string t = target;
            if (string.IsNullOrEmpty(t) || !Directory.Exists(t)) return "There is no install folder to remove.";
            string full = Path.GetFullPath(t).TrimEnd('\\');
            if (Path.GetPathRoot(full).TrimEnd('\\').Equals(full, StringComparison.OrdinalIgnoreCase)) return "That is a whole drive.";
            if (!File.Exists(Path.Combine(full, @"setup\progress.json"))) return "This folder has no setup\\progress.json, so setup didn't make it.";
            if (full.IndexOf(@"\steamapps", StringComparison.OrdinalIgnoreCase) >= 0) return "This folder is inside a Steam library.";
            foreach (var k in new[] { "lp2", "lp1" })
            {
                string src = J.S(det, k, "path");
                if (!string.IsNullOrEmpty(src) && (Inside(src, full) || Inside(full, src))) return "This folder overlaps your " + (k == "lp2" ? "Lost Planet 2" : "Lost Planet 1") + " folder.";
            }
            if (Inside(Engine.Kit, full)) return "The setup kit itself is inside this folder; move the kit somewhere else first.";
            var s = ReadStatus(Path.Combine(full, @"setup\status.json"));
            if (s != null && J.S(s, "state") == "running")
            {
                try { var p = Process.GetProcessById((int)J.D(s, "pid")); if (!p.HasExited) return "Setup is still running for this folder."; } catch { }
            }
            return null;
        }
        static bool Inside(string child, string parent)
        {
            string c = Path.GetFullPath(child).TrimEnd('\\') + "\\", p = Path.GetFullPath(parent).TrimEnd('\\') + "\\";
            return c.StartsWith(p, StringComparison.OrdinalIgnoreCase);
        }
        void AskUninstall()
        {
            string why = UninstallRefusal();
            if (why != null) { ShowOverlay("Can't uninstall", why + " Nothing was removed.", null, "OK", (Action)delegate { }, true); return; }
            double gb = J.D(det, "target", "haveBytes");
            ShowOverlay("Remove Lost Planet Combined?",
                "This deletes " + target + (gb > 1e8 ? " (" + Gb(gb) + ")" : "") + ": the game copy, the converted Lost Planet 1 content and the setup log. Your Lost Planet 1 and 2 folders are not touched. This can't be undone.",
                null, "Remove", (Action)Uninstall, false, "Cancel", (Action)delegate { }, true);
        }
        public void Uninstall()
        {
            string why = UninstallRefusal();
            if (why != null) { ShowOverlay("Can't uninstall", why, null, "OK", (Action)delegate { }, true); return; }
            mode = Mode.Uninstalling;
            pageSetup.Visible = false; pageRun.Visible = true;
            header.Invalidate(); UpdateButtons(); Invalidate(true);
            string t = Path.GetFullPath(target);
            ThreadPool.QueueUserWorkItem(delegate
            {
                string err = null; int n = 0;
                try
                {
                    // the desktop shortcut setup made, if it points into this folder
                    string lnk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "Lost Planet Combined.lnk");
                    if (File.Exists(lnk) && LinkPointsInto(lnk, t)) File.Delete(lnk);
                    // depth first; a junction / symbolic link is removed as a link and never entered, so nothing
                    // outside the install folder can be touched
                    var stack = new Stack<KeyValuePair<DirectoryInfo, bool>>();
                    stack.Push(new KeyValuePair<DirectoryInfo, bool>(new DirectoryInfo(t), false));
                    while (stack.Count > 0)
                    {
                        var top = stack.Pop();
                        var d = top.Key;
                        if (top.Value)   // children gone: the folder itself
                        {
                            try { d.Attributes = FileAttributes.Directory; d.Delete(false); } catch (Exception e) { if (err == null) err = d.FullName + ": " + e.Message; }
                            continue;
                        }
                        stack.Push(new KeyValuePair<DirectoryInfo, bool>(d, true));
                        foreach (var fi in d.EnumerateFileSystemInfos())
                        {
                            bool link = (fi.Attributes & FileAttributes.ReparsePoint) != 0;
                            var sub = fi as DirectoryInfo;
                            if (sub != null && !link) { stack.Push(new KeyValuePair<DirectoryInfo, bool>(sub, false)); continue; }
                            try
                            {
                                if ((fi.Attributes & FileAttributes.ReadOnly) != 0) fi.Attributes &= ~FileAttributes.ReadOnly;
                                if (sub != null) Directory.Delete(sub.FullName, false);   // the link only
                                else fi.Delete();
                            }
                            catch (Exception e) { if (err == null) err = fi.FullName + ": " + e.Message; }
                            if (++n % 250 == 0) { int k = n; BeginInvoke((Action)delegate { uninstallMsg = k + " files removed"; stage.Invalidate(); }); }
                        }
                    }
                }
                catch (Exception e) { if (err == null) err = e.Message; }
                BeginInvoke((Action)delegate { UninstallDone(err); });
            });
        }
        static bool LinkPointsInto(string lnk, string folder)
        {
            try
            {
                var b = File.ReadAllBytes(lnk);
                string a = Encoding.Default.GetString(b), u = Encoding.Unicode.GetString(b);
                return a.IndexOf(folder, StringComparison.OrdinalIgnoreCase) >= 0 || u.IndexOf(folder, StringComparison.OrdinalIgnoreCase) >= 0;
            }
            catch { return false; }
        }
        void UninstallDone(string err)
        {
            mode = Mode.Setup;
            pageRun.Visible = false; pageSetup.Visible = true;
            header.Invalidate();
            if (err != null) ShowOverlay("Some files couldn't be removed", err + "  Close the game if it runs, then try Uninstall again.", null, "OK", (Action)delegate { }, true);
            else ShowOverlay("Removed", "Lost Planet Combined was removed from " + target + ". Your Lost Planet 1 and 2 folders are unchanged.", null, "OK", (Action)delegate { }, true);
            StartDetect();
        }

        // ------------------------------------------------------------- tests: screenshots + the controls the script drives
        public void Shot(string path)
        {
            using (var b = new Bitmap(Width, Height))
            {
                DrawToBitmap(b, new Rectangle(0, 0, Width, Height));
                if (overlay.Visible)   // DrawToBitmap paints children in reverse z-order: put the dialog on top ourselves
                    using (var ob = new Bitmap(overlay.Width, overlay.Height))
                    using (var g = Graphics.FromImage(b))
                    {
                        overlay.DrawToBitmap(ob, new Rectangle(0, 0, ob.Width, ob.Height));
                        g.DrawImage(ob, overlay.Left, overlay.Top);
                    }
                Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
                b.Save(path, ImageFormat.Png);
            }
        }
        public bool Detecting { get { return detecting; } }
        public string ModeName { get { return mode.ToString(); } }
        public string StatusStep { get { return J.S(st, "step"); } }
        public string StatusState { get { return J.S(st, "state"); } }
        public bool StatusPlay { get { return J.B(st, "play"); } }
        public double BuildDone { get { return J.D(st, "build", "done"); } }
        public long CopyBytes { get { return copyBytes; } }
        public bool OverlayUp { get { return overlay.Visible; } }
        public void Press(string what)
        {
            LpButton b = null;
            switch (what)
            {
                case "install": b = btnInstall; break;
                case "play": b = pageRun.Visible ? btnPlay : btnPlay1; break;
                case "stop": b = btnStop; break;
                case "log": b = pageRun.Visible ? btnLog : btnLog1; break;
                case "uninstall": b = btnUninstall; break;
                case "back": b = btnBack; break;
                case "retry": b = btnRetry; break;
                case "close": Close(); return;
                case "tray": GoToTray(); return;
                case "untray": ShowFromTray(); return;
            }
            if (b == null) { foreach (var o in ovButtons) if (o.Text.Replace("&", "").StartsWith(what, StringComparison.OrdinalIgnoreCase)) b = o; }
            if (b == null) throw new Exception("no button " + what);
            if (!b.Enabled || !b.Visible) throw new Exception("button " + what + " is not available");
            b.PerformClick();
        }
        public void FocusOn(string what)
        {
            if (what == "install") btnInstall.Focus();
            else foreach (var r in rows) if (r.Key == what) r.Path.Box.Focus();
        }
    }

    // ------------------------------------------------------------------ tests: drive the window from a command file
    // one command per line:  set lp2|lp1|target <path>  |  wait-detect  |  shot <file.png>  |  click <button>
    //   wait-step <id> [s]  |  wait-state <state> [s]  |  wait-play [s]  |  wait-mode <mode> [s]  |  wait-build <n> [s]
    //   wait-copy <GB> [s]  |  sleep <s>  |  exit
    class Scripter
    {
        static string logPath;
        readonly SetupForm f;
        readonly List<string> cmds = new List<string>();
        int pc;
        DateTime waitStart;
        readonly System.Windows.Forms.Timer t = new System.Windows.Forms.Timer();
        public Scripter(SetupForm form, string file)
        {
            f = form;
            foreach (var l in File.ReadAllLines(file)) { var s = l.Trim(); if (s.Length > 0 && !s.StartsWith("#")) cmds.Add(s); }
            logPath = Path.ChangeExtension(file, ".out.txt");
            File.WriteAllText(logPath, "");
        }
        public static void Log(string s)
        {
            if (logPath == null) return;
            File.AppendAllText(logPath, DateTime.Now.ToString("HH:mm:ss", CultureInfo.InvariantCulture) + " " + s + "\r\n");
        }
        public void Start() { t.Interval = 250; t.Tick += delegate { Step(); }; waitStart = DateTime.Now; t.Start(); Log("script: " + cmds.Count + " commands"); }
        void Next() { pc++; waitStart = DateTime.Now; }
        void Step()
        {
            if (pc >= cmds.Count) { Log("script done"); t.Stop(); Environment.Exit(0); return; }
            string c = cmds[pc];
            var parts = c.Split(new[] { ' ' }, 2);
            string op = parts[0], arg = parts.Length > 1 ? parts[1].Trim() : "";
            double limit = 600;
            string a0 = arg;
            var sp = arg.Split(' ');
            if (op.StartsWith("wait-") && sp.Length > 1) { double.TryParse(sp[sp.Length - 1], NumberStyles.Float, CultureInfo.InvariantCulture, out limit); a0 = string.Join(" ", sp, 0, sp.Length - 1); }
            bool waitDone = false;
            try
            {
                switch (op)
                {
                    case "set": { var kv = arg.Split(new[] { ' ' }, 2); f.SetPath(kv[0], kv.Length > 1 ? kv[1] : ""); Log(c); Next(); return; }
                    case "shot": f.Shot(arg); Log("shot " + arg + " (mode " + f.ModeName + ", step " + f.StatusStep + ")"); Next(); return;
                    case "click": Log(c); f.Press(arg); Next(); return;
                    case "focus": f.FocusOn(arg); Next(); return;
                    case "unlink":   // tests: remove a directory junction (never a real folder) to make a folder vanish
                        if ((File.GetAttributes(arg) & FileAttributes.ReparsePoint) == 0) throw new Exception(arg + " is not a junction");
                        Directory.Delete(arg, false); Log(c); Next(); return;
                    case "sleep": if ((DateTime.Now - waitStart).TotalSeconds >= double.Parse(arg, CultureInfo.InvariantCulture)) Next(); return;
                    case "exit": Log("exit"); Environment.Exit(0); return;
                    case "wait-detect": waitDone = !f.Detecting; break;
                    case "wait-step": waitDone = f.StatusStep == a0; break;
                    case "wait-state": waitDone = f.StatusState == a0; break;
                    case "wait-mode": waitDone = f.ModeName == a0; break;
                    case "wait-play": waitDone = f.StatusPlay; if (sp.Length == 1 && a0.Length > 0) double.TryParse(a0, NumberStyles.Float, CultureInfo.InvariantCulture, out limit); break;
                    case "wait-build": waitDone = f.BuildDone >= double.Parse(a0, CultureInfo.InvariantCulture); break;
                    case "wait-copy": waitDone = f.CopyBytes >= double.Parse(a0, CultureInfo.InvariantCulture) * 1024 * 1024 * 1024; break;
                    default: Log("unknown command: " + c); Next(); return;
                }
            }
            catch (Exception e) { Log("ERROR in '" + c + "': " + e.Message); Next(); return; }
            if (waitDone) { Log(c + " ok after " + (DateTime.Now - waitStart).TotalSeconds.ToString("0", CultureInfo.InvariantCulture) + " s"); Next(); }
            else if ((DateTime.Now - waitStart).TotalSeconds > limit) { Log("TIMEOUT " + c + " (mode " + f.ModeName + ", step " + f.StatusStep + ", state " + f.StatusState + ")"); Next(); }
        }
    }

    static class Crash
    {
        public static SetupForm Form;
        static int busy;
        public static void Report(Exception ex, Opts o)
        {
            if (Interlocked.Exchange(ref busy, 1) != 0) return;
            string text = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture) + " Setup.exe: unexpected error: " + (ex != null ? ex.ToString() : "(unknown)");
            string log = null;
            try
            {
                string t = Form != null ? Form.TargetDir : null;
                log = t != null && Directory.Exists(Path.Combine(t, "setup")) ? Path.Combine(t, @"setup\setup.log")
                                                                              : Path.Combine(Path.GetTempPath(), "LostPlanetCombined-setup-error.log");
                File.AppendAllText(log, "[" + text + "]" + Environment.NewLine);
            }
            catch { }
            Scripter.Log("CRASH " + text);
            if (o.Script == null)
            {
                try
                {
                    string nl = Environment.NewLine;
                    MessageBox.Show("Setup hit an unexpected problem and has to close." + nl + nl + (ex != null ? ex.Message : "") + nl + nl +
                        "Nothing is lost: open Setup again and it continues where it stopped (a running conversion keeps going)." + nl +
                        "Details: " + (log ?? "(no log)"),
                        "Lost Planet Combined setup", MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
                catch { }
            }
            Environment.Exit(3);
        }
    }

    static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            var o = new Opts();
            for (int i = 0; i < args.Length; i++)
            {
                string a = args[i].ToLowerInvariant(), v = i + 1 < args.Length ? args[i + 1] : null;
                if (a == "--lp2") { o.Lp2 = v; i++; }
                else if (a == "--lp1") { o.Lp1 = v; i++; }
                else if (a == "--target") { o.Target = v; i++; }
                else if (a == "--script") { o.Script = Path.GetFullPath(v); i++; }
                else if (a == "--scale") { float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out o.Scale); i++; }
                else if (a == "--no-steam") o.NoSteam = true;
                else if (a == "--no-shortcut") o.NoShortcut = true;
                else if (a == "--make-ico") { Theme.WriteIco(v); return 0; }
            }
            string exeDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
            Engine.Kit = exeDir;
            Engine.Script = Path.Combine(exeDir, @"setup\Setup.ps1");
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            // never the .NET crash dialog: log it, then our own plain-words box (tests: no box at all, exit 3)
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
            Application.ThreadException += delegate(object s, ThreadExceptionEventArgs e) { Crash.Report(e.Exception, o); };
            AppDomain.CurrentDomain.UnhandledException += delegate(object s, UnhandledExceptionEventArgs e) { Crash.Report(e.ExceptionObject as Exception, o); };
            if (!File.Exists(Engine.Script))
            {
                MessageBox.Show("setup\\Setup.ps1 is missing next to Setup.exe (" + Engine.Script + ").\n\nUnpack the whole kit zip, then start Setup.exe from the unpacked folder (not from inside the zip).",
                    "Lost Planet Combined setup", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 2;
            }
            // one window at a time (a second start brings the first one forward); tests may run beside it
            bool first = true;
            Mutex mx = null;
            if (o.Script == null)
            {
                mx = new Mutex(true, "Local\\LostPlanetCombined.Setup", out first);
                if (!first)
                {
                    IntPtr h = Native.FindWindow(null, "Lost Planet Combined setup");
                    if (h != IntPtr.Zero) { Native.ShowWindow(h, 5); Native.ShowWindow(h, 9); Native.SetForegroundWindow(h); }
                    return 0;
                }
            }
            var form = new SetupForm(o);
            Crash.Form = form;
            Application.Run(form);
            GC.KeepAlive(mx);
            return 0;
        }
    }
}
