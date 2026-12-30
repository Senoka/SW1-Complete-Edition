// The window's pictures and letters: all from the player's own discs, read into <data>/art by setup/art.py. Until a disc is there the window is
// plain, with the letters of Windows.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace Swce
{
    static class Art
    {
        public struct Letter { public Int32Rect Place; }
        public static bool Lettered;  // the game's letters are there
        static readonly Dictionary<string, BitmapSource> sheets = new Dictionary<string, BitmapSource>();
        static readonly Dictionary<string, Dictionary<char, Letter>> letters = new Dictionary<string, Dictionary<char, Letter>>();
        static readonly Dictionary<string, BitmapSource> inked = new Dictionary<string, BitmapSource>();  // letters in a colour, as they are asked for

        public static string Folder { get { return Path.Combine(Program.Data, "art"); } }

        public static BitmapSource Picture(string name)  // or nothing
        {
            BitmapSource known;
            if (sheets.TryGetValue(name, out known)) return known;
            string file = Path.Combine(Folder, name + ".png");
            if (!File.Exists(file)) return null;
            try
            {
                BitmapImage b = new BitmapImage();
                b.BeginInit(); b.CacheOption = BitmapCacheOption.OnLoad; b.UriSource = new Uri(file); b.EndInit(); b.Freeze();
                BitmapSource s = new FormatConvertedBitmap(b, PixelFormats.Bgra32, null, 0);
                byte[] dots = new byte[s.PixelWidth * s.PixelHeight * 4];
                s.CopyPixels(dots, s.PixelWidth * 4, 0);
                s = BitmapSource.Create(s.PixelWidth, s.PixelHeight, 96, 96, PixelFormats.Bgra32, null, dots, s.PixelWidth * 4); s.Freeze();
                return sheets[name] = s;
            }
            catch (IOException) { return null; }
            catch (NotSupportedException) { return null; }
        }

        // A light picture in a colour; its dark rim stays dark.
        public static BitmapSource Tint(BitmapSource from, Color to)
        {
            int w = from.PixelWidth, h = from.PixelHeight;
            byte[] dots = new byte[w * h * 4];
            from.CopyPixels(dots, w * 4, 0);
            for (int i = 0; i < dots.Length; i += 4)
            {
                double light = Math.Min(1, dots[i + 2] / 192.0);
                dots[i] = (byte)(to.B * light); dots[i + 1] = (byte)(to.G * light); dots[i + 2] = (byte)(to.R * light); dots[i + 3] = (byte)(dots[i + 3] * to.A / 255);
            }
            BitmapSource b = BitmapSource.Create(w, h, 96, 96, PixelFormats.Bgra32, null, dots, w * 4); b.Freeze();
            return b;
        }

        public static void Load()
        {
            sheets.Clear(); letters.Clear(); inked.Clear(); Lettered = false;
            string file = Path.Combine(Folder, "letters.txt");
            if (!File.Exists(file) || Picture("text") == null || Picture("serif") == null) return;
            foreach (string[] w in File.ReadAllLines(file).Select(l => l.Split(' ')).Where(l => l.Length == 6))
            {
                if (!letters.ContainsKey(w[0])) letters[w[0]] = new Dictionary<char, Letter>();
                int[] n = w.Skip(1).Select(s => int.Parse(s, CultureInfo.InvariantCulture)).ToArray();
                letters[w[0]][(char)n[0]] = new Letter { Place = new Int32Rect(n[1], n[2], n[3], n[4]) };
            }
            Lettered = letters.ContainsKey("text") && letters.ContainsKey("serif");
        }

        // The sheet a letter is on: the one asked for, else the other; nothing if the game does not have it.
        public static string SheetOf(char c, bool serif)
        {
            string first = serif ? "serif" : "text", second = serif ? "text" : "serif";
            return letters[first].ContainsKey(c) ? first : letters[second].ContainsKey(c) ? second : null;
        }

        public static Int32Rect PlaceOf(string sheet, char c) { return letters[sheet][c].Place; }

        public static BitmapSource Inked(string sheet, char c, Color colour)
        {
            string key = sheet + c + colour;
            BitmapSource b;
            if (inked.TryGetValue(key, out b)) return b;
            Int32Rect r = PlaceOf(sheet, c);
            BitmapSource all = Picture(sheet);
            int left = Math.Max(0, r.X - 1), right = Math.Min(all.PixelWidth, r.X + r.Width + 1);  // the rim beside it too
            return inked[key] = Tint(new CroppedBitmap(all, new Int32Rect(left, r.Y, right - left, Math.Min(r.Height, all.PixelHeight - r.Y))), colour);
        }
    }

    // A text in the game's letters. '\u2713' is the little sword with which the game marks what is chosen.
    public class Words : FrameworkElement
    {
        const FrameworkPropertyMetadataOptions Anew = FrameworkPropertyMetadataOptions.AffectsMeasure | FrameworkPropertyMetadataOptions.AffectsRender;
        public static readonly DependencyProperty TextProperty = DependencyProperty.Register("Text", typeof(string), typeof(Words), new FrameworkPropertyMetadata("", Anew));
        public static readonly DependencyProperty SerifProperty = DependencyProperty.Register("Serif", typeof(bool), typeof(Words), new FrameworkPropertyMetadata(false, Anew));
        public static readonly DependencyProperty WrapProperty = DependencyProperty.Register("Wrap", typeof(bool), typeof(Words), new FrameworkPropertyMetadata(false, Anew));
        public static readonly DependencyProperty MiddleProperty = DependencyProperty.Register("Middle", typeof(bool), typeof(Words), new FrameworkPropertyMetadata(false, FrameworkPropertyMetadataOptions.AffectsRender));
        public static readonly DependencyProperty SizeProperty = DependencyProperty.Register("Size", typeof(double), typeof(Words), new FrameworkPropertyMetadata(1.0, Anew));
        public static readonly DependencyProperty InkProperty = DependencyProperty.Register("Ink", typeof(Brush), typeof(Words), new FrameworkPropertyMetadata(Brushes.White, FrameworkPropertyMetadataOptions.AffectsRender));
        public string Text { get { return (string)GetValue(TextProperty); } set { SetValue(TextProperty, value); } }
        public bool Serif { get { return (bool)GetValue(SerifProperty); } set { SetValue(SerifProperty, value); } }
        public bool Wrap { get { return (bool)GetValue(WrapProperty); } set { SetValue(WrapProperty, value); } }
        public bool Middle { get { return (bool)GetValue(MiddleProperty); } set { SetValue(MiddleProperty, value); } }  // lines one under the other, each in the middle
        public double Size { get { return (double)GetValue(SizeProperty); } set { SetValue(SizeProperty, value); } }  // 1: dot for dot
        public Brush Ink { get { return (Brush)GetValue(InkProperty); } set { SetValue(InkProperty, value); } }
        List<string> lines = new List<string>();

        public Words() { RenderOptions.SetBitmapScalingMode(this, BitmapScalingMode.HighQuality); }

        string Clean { get { return (Text ?? "").Replace('\\', '/').Replace("\r", ""); } }
        bool Ours { get { return Art.Lettered && Clean.All(c => c == ' ' || c == '\n' || c == '\u2713' || Art.SheetOf(c, Serif) != null); } }  // a file's name may have others
        double High { get { return (Serif ? 28 : 20) * Size; } }

        // How large a letter of the other sheet is drawn, to be as tall as its neighbours: capitals are 15 dots tall in "serif", 13 in "text".
        double Fit(string sheet) { return Size * (sheet == "serif" == Serif ? 1 : Serif ? 15.0 / 13 : 13.0 / 15); }

        FormattedText Plain(string s)
        {
            return new FormattedText(s, CultureInfo.InvariantCulture, FlowDirection.LeftToRight, new Typeface(Serif ? "Georgia" : "Segoe UI"), (Serif ? 20 : 15.5) * Size, Ink);
        }

        double Wide(string s)
        {
            if (!Ours) return Plain(s).WidthIncludingTrailingWhitespace;
            double x = 0;
            foreach (char c in s) x += Step(c);
            return x;
        }

        double Step(char c)
        {
            if (c == ' ') return Math.Round((Serif ? 9 : 6) * Size);
            if (c == '\u2713') return 24 * Size;
            string sheet = Art.SheetOf(c, Serif);
            return Art.PlaceOf(sheet, c).Width * Fit(sheet) + 2 * Size;
        }

        protected override Size MeasureOverride(Size room)
        {
            lines = new List<string>();
            foreach (string part in Clean.Split('\n'))
            {
                if (Wide(part) <= room.Width) { lines.Add(part); continue; }
                if (!Wrap)  // cut short
                {
                    string s = part;
                    while (s.Length > 1 && Wide(s + "...") > room.Width) s = s.Substring(0, s.Length - 1);
                    lines.Add(s + "...");
                    continue;
                }
                string line = "";
                foreach (string word in part.Split(' '))
                {
                    if (line != "" && Wide(line + " " + word) > room.Width) { lines.Add(line); line = word; }
                    else line = line == "" ? word : line + " " + word;
                }
                lines.Add(line);
            }
            return new Size(Math.Min(room.Width, lines.Max(l => Wide(l))), Math.Ceiling(High * lines.Count));
        }

        protected override Size ArrangeOverride(Size room) { return room; }

        protected override void OnRender(DrawingContext to)
        {
            to.DrawRectangle(Brushes.Transparent, null, new Rect(RenderSize));  // so that it can be pointed at everywhere
            double y = 0;
            SolidColorBrush ink = Ink as SolidColorBrush ?? Brushes.White;
            bool ours = Ours;
            foreach (string line in lines)
            {
                double x = Middle ? Math.Max(0, Math.Round((RenderSize.Width - Wide(line)) / 2)) : 0;
                if (!ours) to.DrawText(Plain(line), new Point(x, y));
                foreach (char c in ours ? line : "")
                {
                    if (c == '\u2713')
                    {
                        BitmapSource sword = Art.Picture("sword");
                        if (sword != null) to.DrawImage(sword, new Rect(x, y + (High - 21 * Size) / 2, 21 * Size, 21 * Size));
                    }
                    else if (c != ' ')
                    {
                        string sheet = Art.SheetOf(c, Serif);
                        double fit = Fit(sheet);
                        BitmapSource b = Art.Inked(sheet, c, ink.Color);
                        double foot = (sheet == "serif") == Serif ? 0 : Serif ? 5 * Size : -2 * Size;  // both stand on one line
                        if (sheet == "text" && (c == '.' || c == ',')) foot -= 2 * Size;  // they hang two dots low on their sheet
                        to.DrawImage(b, new Rect(Size == 1 ? Math.Round(x) - 1 : x - fit, y + foot, b.PixelWidth * fit, b.PixelHeight * fit));
                    }
                    x += Step(c);
                }
                y += High;
            }
        }
    }
}
