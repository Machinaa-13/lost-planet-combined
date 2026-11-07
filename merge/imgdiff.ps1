# Merge 2026-11-06: screenshot compare for smoke.py --hud (System.Drawing + C#; no Python image libraries on this PC).
# Prints one JSON line.
#   -Cur a.png -Golden g.png        the shot and its known-good image (same size, else a size error)
#   -Live b.png[;b2.png...]         later shots of the same place: pixels that change between a and any of them are
#                                   live (animated / clocks / fps / video) and left out (dilated 3 px)
#   -NoHud c.png                    the same frame with shot.hideHud 1: pixels where a and c differ = the HUD layer
#                                   (dilated 2 px); only those (and -GoldenMask's) are compared. Without it: whole frame
#   -GoldenMask gm.png              the golden's HUD mask (white = HUD)
#   -OutMask m.png                  writes the current HUD mask (white = HUD)
#   -OutDiff d.png                  dim grey shot; red = changed, green tint = compared, blue tint = live / excluded
#   -OutLive l.png / -GoldenLive gl.png   write this run's live mask / add the golden run's live mask to it
#   -Tol 24                         per-channel difference that counts as a change (0-255)
#   -Exclude "x0,y0,x1,y1;..."      rectangles left out, as fractions of width / height
param([Parameter(Mandatory)][string]$Cur, [string]$Golden = '', [string]$Live = '', [string]$NoHud = '',
      [string]$GoldenMask = '', [string]$OutMask = '', [string]$OutDiff = '', [int]$Tol = 24, [string]$Exclude = '',
      [string]$OutLive = '', [string]$GoldenLive = '')
$ErrorActionPreference = "Stop"
function Abs([string]$p) { if (-not $p) { return '' }; $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($p) }
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.IO;
using System.Text;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.Runtime.InteropServices;
public static class MergeImgDiff {
    static int[] Load(string p, out int w, out int h) {
        using (var b = new Bitmap(p)) {
            w = b.Width; h = b.Height;
            var d = b.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            var px = new int[w * h];
            Marshal.Copy(d.Scan0, px, 0, px.Length);
            b.UnlockBits(d);
            return px;
        }
    }
    static void Save(string p, int[] px, int w, int h) {
        using (var b = new Bitmap(w, h, PixelFormat.Format32bppArgb)) {
            var d = b.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            Marshal.Copy(px, 0, d.Scan0, px.Length);
            b.UnlockBits(d);
            b.Save(p, ImageFormat.Png);
        }
    }
    static int D(int a, int b) {
        int r = Math.Abs(((a >> 16) & 255) - ((b >> 16) & 255)), g = Math.Abs(((a >> 8) & 255) - ((b >> 8) & 255)),
            bl = Math.Abs((a & 255) - (b & 255));
        return Math.Max(r, Math.Max(g, bl));
    }
    static bool[] DiffMask(int[] a, int[] b, int tol) {
        var m = new bool[a.Length];
        for (int i = 0; i < a.Length; i++) m[i] = D(a[i], b[i]) > tol;
        return m;
    }
    static bool[] Dilate(bool[] m, int w, int h, int r) {
        var t = new bool[m.Length];
        for (int y = 0; y < h; y++) {
            int last = -100000;
            for (int x = 0; x < w; x++) { if (m[y * w + x]) last = x; if (x - last <= r) t[y * w + x] = true; }
            last = 100000;
            for (int x = w - 1; x >= 0; x--) { if (m[y * w + x]) last = x; if (last - x <= r) t[y * w + x] = true; }
        }
        var o = new bool[m.Length];
        for (int x = 0; x < w; x++) {
            int last = -100000;
            for (int y = 0; y < h; y++) { if (t[y * w + x]) last = y; if (y - last <= r) o[y * w + x] = true; }
            last = 100000;
            for (int y = h - 1; y >= 0; y--) { if (t[y * w + x]) last = y; if (last - y <= r) o[y * w + x] = true; }
        }
        return o;
    }
    static string J(string s) { return "\"" + s.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\""; }
    static string Err(string s) { return "{\"ok\":false,\"error\":" + J(s) + "}"; }
    static void SaveMask(string p, bool[] m, int w, int h) {
        var px = new int[m.Length];
        for (int i = 0; i < m.Length; i++) px[i] = m[i] ? unchecked((int)0xFFFFFFFF) : unchecked((int)0xFF000000);
        Save(p, px, w, h);
    }
    public static string Run(string cur, string golden, string live, string nohud, string gmask, string outMask,
                             string outDiff, int tol, string exclude, string outLive, string goldenLive) {
        int w, h;
        var a = Load(cur, out w, out h);
        int n = w * h;
        var sb = new StringBuilder("{\"ok\":true,\"width\":" + w + ",\"height\":" + h);
        bool[] lv = new bool[n];
        foreach (var lp in live.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries)) {  // several: union
            int lw, lh; var b = Load(lp, out lw, out lh);
            if (lw != w || lh != h) { sb.Append(",\"live_note\":\"a live shot has another size\""); continue; }
            var m = Dilate(DiffMask(a, b, tol), w, h, 3);
            for (int i = 0; i < n; i++) lv[i] = lv[i] || m[i];
        }
        if (outLive.Length > 0) SaveMask(outLive, lv, w, h);
        if (goldenLive.Length > 0 && File.Exists(goldenLive)) {
            int gw0, gh0; var gl = Load(goldenLive, out gw0, out gh0);
            if (gw0 == w && gh0 == h) for (int i = 0; i < n; i++) lv[i] = lv[i] || ((gl[i] >> 8) & 255) > 127;
        }
        foreach (var r in exclude.Split(new[] { ';' }, StringSplitOptions.RemoveEmptyEntries)) {
            var f = r.Split(',');
            if (f.Length != 4) continue;
            int x0 = (int)(double.Parse(f[0], CultureInfo.InvariantCulture) * w), y0 = (int)(double.Parse(f[1], CultureInfo.InvariantCulture) * h);
            int x1 = (int)(double.Parse(f[2], CultureInfo.InvariantCulture) * w), y1 = (int)(double.Parse(f[3], CultureInfo.InvariantCulture) * h);
            for (int y = Math.Max(0, y0); y < Math.Min(h, y1); y++)
                for (int x = Math.Max(0, x0); x < Math.Min(w, x1); x++) lv[y * w + x] = true;
        }
        bool[] hud = null;
        if (nohud.Length > 0) {
            int cw, ch; var c = Load(nohud, out cw, out ch);
            if (cw != w || ch != h) return Err("no-HUD shot is " + cw + "x" + ch);
            hud = Dilate(DiffMask(a, c, tol), w, h, 2);
            if (outMask.Length > 0) {
                var px = new int[n];
                for (int i = 0; i < n; i++) px[i] = hud[i] ? unchecked((int)0xFFFFFFFF) : unchecked((int)0xFF000000);
                Save(outMask, px, w, h);
            }
        }
        long hudN = 0; if (hud != null) foreach (var x in hud) if (x) hudN++;
        sb.Append(",\"hud_px\":" + hudN);
        if (golden.Length == 0 || !File.Exists(golden)) return sb.Append(",\"golden\":\"missing\"}").ToString();
        int gw, gh; var g = Load(golden, out gw, out gh);
        if (gw != w || gh != h) return Err("size: shot " + w + "x" + h + ", golden " + gw + "x" + gh);
        bool[] gm = null;
        if (hud != null && gmask.Length > 0 && File.Exists(gmask)) {
            int mw, mh; var mp = Load(gmask, out mw, out mh);
            if (mw == w && mh == h) { gm = new bool[n]; for (int i = 0; i < n; i++) gm[i] = ((mp[i] >> 8) & 255) > 127; }
        }
        long region = 0, changed = 0, liveN = 0;
        var diff = new int[n];
        for (int i = 0; i < n; i++) {
            bool inR = hud == null || hud[i] || (gm != null && gm[i]);
            int p = a[i];
            int grey = (((p >> 16) & 255) * 3 + ((p >> 8) & 255) * 6 + (p & 255)) / 20;
            int r = grey, gg = grey, b = grey;
            if (lv[i]) { liveN++; b = Math.Min(255, grey + 90); }
            else if (inR) {
                region++;
                if (D(a[i], g[i]) > tol) { changed++; r = 255; gg = 0; b = 0; }
                else gg = Math.Min(255, grey + 60);
            }
            diff[i] = unchecked((int)0xFF000000) | (r << 16) | (gg << 8) | b;
        }
        if (outDiff.Length > 0) Save(outDiff, diff, w, h);
        sb.Append(",\"golden\":\"compared\",\"region_px\":" + region + ",\"changed_px\":" + changed + ",\"live_px\":" + liveN);
        sb.Append(",\"changed_pct\":" + (region > 0 ? (100.0 * changed / region) : 0).ToString("0.###", CultureInfo.InvariantCulture));
        sb.Append(",\"region_pct_of_frame\":" + (100.0 * region / n).ToString("0.##", CultureInfo.InvariantCulture) + "}");
        return sb.ToString();
    }
}
'@
try {
    $lives = (($Live -split ';') | Where-Object { $_ } | ForEach-Object { Abs $_ }) -join ';'
    $out = [MergeImgDiff]::Run((Abs $Cur), (Abs $Golden), $lives, (Abs $NoHud), (Abs $GoldenMask), (Abs $OutMask),
                               (Abs $OutDiff), $Tol, $Exclude, (Abs $OutLive), (Abs $GoldenLive))
} catch { $out = '{"ok":false,"error":' + (ConvertTo-Json ([string]$_.Exception.Message)) + '}' }
[Console]::Out.WriteLine($out)
