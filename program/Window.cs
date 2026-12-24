// The window: window.xaml with its pictures (art/paint.py), all of them inside the program. Three pages: Setup (the two discs), Work (the game is
// being made), Home (Play). It looks into the discs with setup/discs.py, so there is one set of rules for what a right disc is.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using System.Windows.Threading;
using Path = System.IO.Path;

class MainWindow
{
    const string Web = "https://github.com/Senoka/SW1-Complete-Edition";
    static readonly string[][] Stages = { new[] { "Reading your discs", "0" }, new[] { "Translating", "0.13" }, new[] { "Building", "0.16" }, new[] { "Finishing", "0.98" } };
    static readonly string[] Tips = {
        "The game's own code is turned into a Windows program here, just for your PC.",
        "OPTIONS, then GRAPHICS: wider view, higher camera, more soldiers, shadows and light.",
        "L1 or R1 on the GRAPHICS page opens a second page with all the effects.",
        "Don't like the castle stages? OPTIONS, SETTINGS, SKIP CASTLES.",
        "F5 saves anywhere, F8 loads it again, F11 is full screen.",
        "Your discs are only read. Nothing on them is changed.",
        "A controller works at once. With a keyboard, F1 in the game shows the keys." };
    Window window;
    Dictionary<string, string> discs;
    Process build, game;
    Group group;
    bool searching, still;
    double bar;
    DateTime started, buildingSince;
    double buildingFrom;
    string lastWord = "", wrong = "";
    StreamWriter log;
    readonly DispatcherTimer tips = new DispatcherTimer { Interval = TimeSpan.FromSeconds(8) };
    int tip;

    T Get<T>(string name) where T : class { return window.FindName(name) as T; }
    TextBlock Text(string name) { return Get<TextBlock>(name); }
    Button Knob(string name) { return Get<Button>(name); }
    Brush Colour(string name) { return (Brush)window.FindResource(name); }
    static Stream Piece(string name) { return Assembly.GetExecutingAssembly().GetManifestResourceStream(name); }

    static BitmapImage Picture(string name)
    {
        BitmapImage b = new BitmapImage();
        b.BeginInit(); b.CacheOption = BitmapCacheOption.OnLoad; b.StreamSource = Piece(name); b.EndInit(); b.Freeze();
        return b;
    }

    public int Run(string[] args)
    {
        string pictures = args.Where(a => a.StartsWith("--pictures=")).Select(a => a.Substring(11)).FirstOrDefault();
        still = pictures != null;
        Application app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        app.DispatcherUnhandledException += (s, e) => { MessageBox.Show(e.Exception.Message, Program.Name, MessageBoxButton.OK, MessageBoxImage.Warning); e.Handled = true; };
        window = (Window)XamlReader.Load(Piece("window.xaml"));
        window.Icon = Picture("seal.png");
        Get<Image>("Scene").Source = Picture("scene.jpg");
        foreach (string n in new[] { "Seal", "Seal2", "Seal3" }) Get<Image>(n).Source = Picture("seal.png");
        Text("Small").Text = "Version " + Assembly.GetExecutingAssembly().GetName().Version.ToString(2) + ". A fan project, not connected with KOEI TECMO or Sony. It plays from your own discs.";
        foreach (string k in Program.Keys) Plate(Get<Canvas>("Plate" + k), k == "XL");
        discs = Program.Discs();
        Get<CheckBox>("Full").IsChecked = File.Exists(FullFile);
        if (Program.Launched) Knob("Shortcut").Visibility = Visibility.Collapsed;  // RecompLauncher makes its own
        Wire(app);
        if (pictures != null) { Pictures(pictures); return 0; }
        if (Environment.GetEnvironmentVariable("PS2_WINDOW_BACK") == "1") window.ShowActivated = false;  // tests
        Show(Program.Built() && Have("SW1") && Have("XL") ? "Home" : "Setup");
        Blossoms();
        window.Closed += (s, e) => { StopBuild(); app.Shutdown(); };
        window.Show();
        string[] places = args.Where(a => !a.StartsWith("--")).ToArray();
        if (places.Length == 0 && !(Have("SW1") && Have("XL"))) places = new[] { Program.Root };
        if (places.Length > 0) Search(places, args.Any(a => !a.StartsWith("--")));
        return app.Run();
    }

    static string FullFile { get { return Path.Combine(Program.Saves, "fullscreen.txt"); } }
    bool Have(string key) { return discs.ContainsKey(key) && File.Exists(discs[key]); }

    void Wire(Application app)
    {
        window.MouseLeftButtonDown += (s, e) => { if (e.ButtonState == MouseButtonState.Pressed) try { window.DragMove(); } catch (InvalidOperationException) { } };
        Knob("Close").Click += (s, e) => Leave();
        Knob("Minimize").Click += (s, e) => window.WindowState = WindowState.Minimized;
        Knob("Play").Click += (s, e) => Play();
        Knob("ToDiscs").Click += (s, e) => Show("Setup");
        Knob("SetupBack").Click += (s, e) => Show("Home");
        Knob("ToSaves").Click += (s, e) => { Directory.CreateDirectory(Program.Saves); Process.Start("explorer.exe", Program.Quote(Program.Saves)); };
        Knob("ToWeb").Click += (s, e) => Process.Start(Web);
        Knob("Shortcut").Click += (s, e) => MakeShortcut();
        Knob("PickFiles").Click += (s, e) =>
        {
            Microsoft.Win32.OpenFileDialog d = new Microsoft.Win32.OpenFileDialog { Multiselect = true, Title = "Your disc images", Filter = "Disc images (*.iso, *.chd)|*.iso;*.chd|All files|*.*" };
            if (d.ShowDialog(window) == true) Search(d.FileNames, true);
        };
        Knob("PickFolder").Click += (s, e) =>
        {
            using (System.Windows.Forms.FolderBrowserDialog d = new System.Windows.Forms.FolderBrowserDialog { Description = "The folder your disc images are in", ShowNewFolderButton = false })
                if (d.ShowDialog() == System.Windows.Forms.DialogResult.OK) Search(new[] { d.SelectedPath }, true);
        };
        Knob("Install").Click += (s, e) => Build();
        Knob("Retry").Click += (s, e) => { if (Have("SW1") && Have("XL")) Build(); else Show("Setup"); };
        Knob("Stop").Click += (s, e) => { StopBuild(); Show(Program.Built() ? "Home" : "Setup"); };
        Knob("OpenLog").Click += (s, e) => { if (File.Exists(LogFile)) Process.Start("notepad.exe", Program.Quote(LogFile)); };
        Get<CheckBox>("Full").Click += (s, e) =>
        {
            Directory.CreateDirectory(Program.Saves);
            if (Get<CheckBox>("Full").IsChecked == true) File.WriteAllText(FullFile, "The game starts in full screen while this file is here.\r\n"); else File.Delete(FullFile);
        };
        DragEventHandler over = (s, e) =>
        {
            bool files = e.Data.GetDataPresent(DataFormats.FileDrop) && build == null;
            e.Effects = files ? DragDropEffects.Copy : DragDropEffects.None; e.Handled = true;
            Get<Border>("DropMark").Visibility = files ? Visibility.Visible : Visibility.Collapsed;
        };
        window.PreviewDragEnter += over; window.PreviewDragOver += over;
        window.PreviewDragLeave += (s, e) => Get<Border>("DropMark").Visibility = Visibility.Collapsed;
        window.Drop += (s, e) =>
        {
            Get<Border>("DropMark").Visibility = Visibility.Collapsed;
            string[] files = e.Data.GetData(DataFormats.FileDrop) as string[];
            if (files != null && build == null) { Show("Setup"); Search(files, true); }
        };
        tips.Tick += (s, e) => NextTip();
    }

    void Leave()
    {
        if (build != null && MessageBox.Show(window, "The game is still being made. Stop here? What is done already is kept for the next time.", Program.Name, MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes) return;
        window.Close();
    }

    void Show(string page)
    {
        foreach (string p in new[] { "Home", "Setup", "Work" }) Get<Grid>(p).Visibility = p == page ? Visibility.Visible : Visibility.Collapsed;
        Get<Rectangle>("Shade").Opacity = page == "Home" ? 0 : 1;
        if (page == "Home")
        {
            Text("HomeNote").Text = Program.Newer() ? "This is a newer version than the game that is made. Press \"Discs and setup\", then \"Update the game\"." : "";
            Knob("Play").Focus();
        }
        if (page == "Setup") UpdateSetup();
    }

    // ---- the discs
    void Plate(Canvas c, bool gold)  // a disc, drawn
    {
        Color a = gold ? Color.FromRgb(0xE6, 0xBC, 0x78) : Color.FromRgb(0xC9, 0x41, 0x4B);
        Action<double, Brush, Brush, double> ring = (size, fill, line, thick) =>
        {
            Ellipse e = new Ellipse { Width = size, Height = size, Fill = fill, Stroke = line, StrokeThickness = thick };
            Canvas.SetLeft(e, 38 - size / 2); Canvas.SetTop(e, 38 - size / 2); c.Children.Add(e);
        };
        GradientStopCollection g = new GradientStopCollection();
        for (int i = 0; i <= 8; i++) g.Add(new GradientStop(i % 2 == 0 ? Color.FromRgb(0x3A, 0x30, 0x55) : Color.FromRgb((byte)(a.R * 0.72), (byte)(a.G * 0.72), (byte)(a.B * 0.72)), i / 8.0));
        ring(76, new LinearGradientBrush(g, 40), new SolidColorBrush(a), 1.5);
        ring(58, null, new SolidColorBrush(Color.FromArgb(0x44, 0xFF, 0xFF, 0xFF)), 1);
        ring(30, new SolidColorBrush(Color.FromRgb(0x1A, 0x15, 0x2C)), new SolidColorBrush(a), 1.2);
        ring(11, new SolidColorBrush(Color.FromRgb(0x0D, 0x0D, 0x1B)), new SolidColorBrush(Color.FromArgb(0x88, 0xFF, 0xFF, 0xFF)), 1);
    }

    void UpdateSetup()
    {
        foreach (string k in Program.Keys)
        {
            bool there = Have(k);
            Text("Disc" + k).Text = there ? Path.GetFileName(discs[k]) : searching ? "Looking..." : discs.ContainsKey(k) ? "No longer at " + discs[k] : "Still needed";
            Text("Disc" + k).ToolTip = there ? discs[k] : null;
            Text("Disc" + k).Foreground = Colour(there ? "Paper" : "Quiet");
            Text("Mark" + k).Text = there ? "\uE73E" : "\uECCA";
            Text("Mark" + k).Foreground = Colour(there ? "Good" : "Gold");
            Get<Border>("Card" + k).BorderBrush = there ? new SolidColorBrush(Color.FromArgb(0xAA, 0xA7, 0xD3, 0xA0)) : new SolidColorBrush(Color.FromArgb(0x55, 0xC3, 0xB4, 0xC2));
            Get<Canvas>("Plate" + k).Opacity = there ? 1 : 0.35;
        }
        bool all = Have("SW1") && Have("XL"), built = Program.Built(), newer = Program.Newer();
        Text("SetupHead").Text = all ? "Both discs are here" : Have("SW1") || Have("XL") ? "One more disc" : "Bring your two discs";
        Knob("Install").IsEnabled = all && !searching;
        Knob("Install").Content = !built ? "Set up the game" : newer ? "Update the game" : "Make it again";
        Knob("SetupBack").Visibility = built && all ? Visibility.Visible : Visibility.Collapsed;
        Text("SetupCost").Text = newer ? "Your saves and settings stay as they are." : built ? "The game is made already. This is only needed after an update."
            : "Your PC makes the game from your discs, once. That takes about 1 to 10 minutes and needs 1.5 GB of space. Nothing is downloaded or installed.";
    }

    static void Walk(string folder, int depth, List<string> found)
    {
        try
        {
            foreach (string f in Directory.GetFiles(folder))
            {
                string kind = Path.GetExtension(f).ToLowerInvariant();
                if (kind == ".iso" || (kind == ".chd" && Regex.IsMatch(Path.GetFileName(f), "samurai", RegexOptions.IgnoreCase))) found.Add(f);
            }
            if (depth < 2) foreach (string d in Directory.GetDirectories(folder)) Walk(d, depth + 1, found);
        }
        catch (UnauthorizedAccessException) { }
        catch (IOException) { }
    }

    static List<string[]> Look(List<string> files)  // path, key, words for each
    {
        List<string[]> answers = new List<string[]>();
        for (int at = 0; at < files.Count; at += 20)
        {
            string[] some = files.Skip(at).Take(20).ToArray();
            ProcessStartInfo how = new ProcessStartInfo(Program.Python, "-I -X utf8 " + Program.Quote(Path.Combine(Program.SetupFolder, "discs.py")) + " look " + string.Join(" ", some.Select(Program.Quote)));
            how.UseShellExecute = false; how.CreateNoWindow = true; how.RedirectStandardOutput = true; how.StandardOutputEncoding = Encoding.UTF8;
            using (Process p = Process.Start(how))
            {
                string[] lines = p.StandardOutput.ReadToEnd().Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
                p.WaitForExit();
                for (int i = 0; i < some.Length; i++)
                {
                    string[] two = i < lines.Length ? lines[i].Split(new[] { '|' }, 2) : new[] { "", "cannot be read" };
                    answers.Add(new[] { some[i], two[0], two.Length > 1 ? two[1] : "" });
                }
            }
        }
        return answers;
    }

    void Search(string[] places, bool asked)
    {
        if (searching || build != null) return;
        if (!File.Exists(Program.Python)) { Text("SetupNote").Text = "The rest of the files is missing here. Unpack the whole zip file into a folder first, then start the program from there."; return; }
        searching = true; Text("SetupNote").Text = ""; UpdateSetup();
        Task.Factory.StartNew(() =>
        {
            List<string> files = new List<string>();
            HashSet<string> named = new HashSet<string>();
            foreach (string place in places)
                if (Directory.Exists(place)) Walk(place, 0, files); else { files.Add(place); named.Add(place); }
            List<string[]> answers = Look(files);
            window.Dispatcher.BeginInvoke(new Action(() => Found(answers, named, asked)));
        }).ContinueWith(t => window.Dispatcher.BeginInvoke(new Action(() => { searching = false; Text("SetupNote").Text = t.Exception.InnerException.Message; UpdateSetup(); })), TaskContinuationOptions.OnlyOnFaulted);
    }

    void Found(List<string[]> answers, HashSet<string> named, bool asked)
    {
        searching = false;
        List<string> notes = new List<string>();
        foreach (IGrouping<string, string[]> one in answers.Where(a => a[1] != "").GroupBy(a => a[1])) discs[one.Key] = one.First()[0];
        foreach (string[] a in answers)
            if (a[1] == "" && (named.Contains(a[0]) || a[2].StartsWith("Samurai Warriors") || a[2].StartsWith("both games"))) notes.Add(Path.GetFileName(a[0]) + ": " + a[2] + ".");
        if (answers.Any(a => a[1] != ""))
        {
            Directory.CreateDirectory(Program.Data);
            File.WriteAllText(Path.Combine(Program.Data, "discs.txt"), string.Concat(Program.Keys.Where(discs.ContainsKey).Select(k => k + "=" + discs[k].Replace('\\', '/') + "\n")), new UTF8Encoding(false));
        }
        else if (asked && notes.Count == 0) notes.Add("Neither of the two games is in there. They have to be .iso or .chd files.");
        Text("SetupNote").Text = Have("SW1") && Have("XL") ? "" : string.Join("\n", notes.Take(2));
        UpdateSetup();
    }

    // ---- making the game
    static string LogFile { get { return Path.Combine(Program.Logs, "setup.log"); } }

    void NextTip() { Text("Tip").Text = Tips[tip++ % Tips.Length]; }

    void Rows(double far, bool bad)
    {
        StackPanel all = Get<StackPanel>("Steps");
        all.Children.Clear();
        for (int i = 0; i < Stages.Length; i++)
        {
            double from = double.Parse(Stages[i][1], CultureInfo.InvariantCulture), to = i + 1 < Stages.Length ? double.Parse(Stages[i + 1][1], CultureInfo.InvariantCulture) : 1;
            bool done = far >= to, now = !done && far >= from;
            string sign = done ? "\uE73E" : now ? (bad ? "\uE711" : "\uE768") : "\uECCA", colour = done ? "Good" : now ? (bad ? "Bad" : "Gold") : "Quiet";
            StackPanel row = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 38, 0), Opacity = done || now ? 1 : 0.55 };
            row.Children.Add(new TextBlock { Text = sign, FontFamily = (FontFamily)window.FindResource("Signs"), FontSize = 14, Foreground = Colour(colour), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 1, 9, 0) });
            row.Children.Add(new TextBlock { Text = Stages[i][0], FontSize = 15.5 });
            all.Children.Add(row);
        }
    }

    void SetBar(double far)
    {
        bar = far;
        Text("Percent").Text = (int)Math.Floor(far * 100 + 0.001) + "%";
        double whole = window.Width - 130;
        if (still) Get<Border>("Bar").Width = Math.Max(10, whole * far);
        else Get<Border>("Bar").BeginAnimation(FrameworkElement.WidthProperty, new DoubleAnimation(Math.Max(10, whole * far), TimeSpan.FromSeconds(0.5)) { EasingFunction = new QuadraticEase() });
    }

    void WorkPage()
    {
        Text("WorkHead").Text = Program.Newer() ? "Updating your game" : "Making your game";
        Text("WorkText").Text = "This is needed only once. You can use the PC meanwhile.";
        Text("WorkText").Foreground = Colour("Quiet");
        Text("WorkDetail").Text = Text("WorkTime").Text = "";
        Knob("Retry").Visibility = Knob("OpenLog").Visibility = Visibility.Collapsed;
        Knob("Stop").Content = "Stop";
        SetBar(0); Rows(0, false); NextTip(); Show("Work");
    }

    void Build()
    {
        if (build != null) return;
        if (game != null) { Text("SetupNote").Text = "The game is running. Close it first."; return; }
        WorkPage();
        started = DateTime.Now; buildingSince = DateTime.MinValue; lastWord = wrong = "";
        Directory.CreateDirectory(Program.Logs);
        log = new StreamWriter(LogFile, false, new UTF8Encoding(false)) { AutoFlush = true };
        log.WriteLine(Program.Name + " " + Assembly.GetExecutingAssembly().GetName().Version.ToString(2) + ", " + Environment.OSVersion + ", " + Environment.ProcessorCount + " threads");
        build = new Process { StartInfo = Program.Setup(Program.Keys.Select(k => "--" + k.ToLowerInvariant() + "=" + discs[k])), EnableRaisingEvents = true };
        Process mine = build;
        DataReceivedEventHandler said = (s, e) => { if (e.Data != null) window.Dispatcher.BeginInvoke(new Action(() => { if (mine == build) Line(e.Data); })); };
        build.OutputDataReceived += said; build.ErrorDataReceived += said;
        build.Start();
        group = new Group(build); Group.Awake(true);
        build.BeginOutputReadLine(); build.BeginErrorReadLine();
        tips.Start();
        Task.Factory.StartNew(() => { mine.WaitForExit(); window.Dispatcher.BeginInvoke(new Action(() => { if (mine == build) Done(mine.ExitCode); }), DispatcherPriority.Background); });
    }

    void Line(string line)
    {
        string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);  // players attach this log to reports: no user name in it
        log.WriteLine(home.Length > 3 ? Regex.Replace(line, Regex.Escape(home).Replace(@"\\", @"[\\/]"), "~", RegexOptions.IgnoreCase) : line);
        Match m = Regex.Match(line, @"^progress ([\d.]+) (.*)$");
        if (!m.Success)
        {
            if (line.StartsWith("wrong-input ")) wrong = Regex.Replace(line, @"^wrong-input \w+ ", "");
            if (line.Trim() != "") lastWord = line.Trim();
            return;
        }
        double far = double.Parse(m.Groups[1].Value, CultureInfo.InvariantCulture);
        SetBar(far); Rows(far, false);
        Text("WorkDetail").Text = m.Groups[2].Value;
        if (far >= 0.16 && far < 0.98)
        {
            if (buildingSince == DateTime.MinValue) { buildingSince = DateTime.Now; buildingFrom = far; }
            double took = (DateTime.Now - buildingSince).TotalSeconds, gone = far - buildingFrom;
            if (took > 8 && gone > 0.04)
            {
                double left = took / gone * (0.98 - far);
                Text("WorkTime").Text = left < 50 ? "less than a minute left" : "about " + Math.Ceiling(left / 60) + " min left";
            }
        }
        else Text("WorkTime").Text = "";
    }

    void StopBuild()
    {
        if (build == null) return;
        build = null;
        group.Dispose(); Group.Awake(false); tips.Stop();
        if (log != null) log.Dispose();
        log = null;
    }

    void Done(int code)
    {
        StopBuild();
        if (code == 0)
        {
            SetBar(1); discs = Program.Discs(); Show("Home");
            int s = (int)(DateTime.Now - started).TotalSeconds;
            Text("HomeNote").Text = "Your game is ready" + (s < 5 ? "." : s < 100 ? ", made in " + s + " seconds." : ", made in " + Math.Round(s / 60.0) + " minutes.");
            window.Activate();
            return;
        }
        Failed(wrong != "" ? wrong : lastWord != "" ? lastWord : "The setup stopped with code " + code + ".");
    }

    void Failed(string why)
    {
        Rows(bar, true);
        Text("WorkHead").Text = "The setup stopped";
        Text("WorkText").Text = why; Text("WorkText").Foreground = Colour("Bad");
        Text("WorkDetail").Text = "What is done already is kept."; Text("WorkTime").Text = ""; Text("Tip").Text = "";
        Knob("Retry").Visibility = Knob("OpenLog").Visibility = Visibility.Visible;
        Knob("Stop").Content = "Back";
    }

    // ---- playing
    void Play()
    {
        if (game != null) return;
        string problem;
        ProcessStartInfo how = Program.GameStart(Get<CheckBox>("Full").IsChecked == true ? new[] { "--fullscreen" } : new string[0], out problem);
        if (how == null) { discs = Program.Discs(); Show("Setup"); Text("SetupNote").Text = problem; return; }
        game = Process.Start(how);
        Process mine = game;
        Knob("Play").Content = "Playing"; Knob("Play").IsEnabled = false;
        window.WindowState = WindowState.Minimized;
        DateTime since = DateTime.Now;
        Task.Factory.StartNew(() =>
        {
            mine.WaitForExit();
            window.Dispatcher.BeginInvoke(new Action(() =>
            {
                game = null; Knob("Play").Content = "Play"; Knob("Play").IsEnabled = true;
                window.WindowState = WindowState.Normal;
                if (mine.ExitCode != 0 && (DateTime.Now - since).TotalSeconds < 30)
                    Text("HomeNote").Text = "The game closed right after it started. Updating the driver of the graphics card often helps. The log is in the saves folder, under logs.";
            }));
        });
    }

    void MakeShortcut()
    {
        Type kind = Type.GetTypeFromProgID("WScript.Shell");
        object shell = Activator.CreateInstance(kind);
        string at = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), Program.Name + ".lnk");
        object link = kind.InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { at });
        string exe = Assembly.GetExecutingAssembly().Location;
        foreach (string[] two in new[] { new[] { "TargetPath", exe }, new[] { "WorkingDirectory", Program.Root }, new[] { "IconLocation", exe + ",0" } })
            link.GetType().InvokeMember(two[0], BindingFlags.SetProperty, null, link, new object[] { two[1] });
        link.GetType().InvokeMember("Save", BindingFlags.InvokeMethod, null, link, null);
        Text("HomeNote").Text = "There is a shortcut on your desktop now.";
    }

    // ---- petals in the wind
    void Blossoms()
    {
        if (!still && !SystemParameters.ClientAreaAnimation) return;
        Canvas air = Get<Canvas>("Petals");
        BitmapImage petal = Picture("petal.png");
        Random r = new Random(still ? 4 : Environment.TickCount);
        for (int i = 0; i < 24; i++)
        {
            double size = 7 + r.NextDouble() * 11, x = window.Width * (0.25 + r.NextDouble() * 0.95), time = 13 + r.NextDouble() * 15;
            RotateTransform turn = new RotateTransform(r.Next(360));
            TranslateTransform move = new TranslateTransform();
            TransformGroup both = new TransformGroup(); both.Children.Add(turn); both.Children.Add(move);
            Image p = new Image { Source = petal, Width = size, Opacity = 0.45 + r.NextDouble() * 0.5, RenderTransform = both, RenderTransformOrigin = new Point(0.5, 0.5) };
            Canvas.SetLeft(p, x); Canvas.SetTop(p, -30);
            air.Children.Add(p);
            if (still) { move.X = -180 * r.NextDouble(); move.Y = r.NextDouble() * window.Height; continue; }
            TimeSpan begin = TimeSpan.FromSeconds(-r.NextDouble() * time);
            move.BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(0, window.Height + 60, TimeSpan.FromSeconds(time)) { RepeatBehavior = RepeatBehavior.Forever, BeginTime = begin });
            move.BeginAnimation(TranslateTransform.XProperty, new DoubleAnimation(0, -260 - r.NextDouble() * 200, TimeSpan.FromSeconds(time)) { RepeatBehavior = RepeatBehavior.Forever, BeginTime = begin });
            turn.BeginAnimation(RotateTransform.AngleProperty, new DoubleAnimation(turn.Angle, turn.Angle + (r.Next(2) == 0 ? 360 : -360), TimeSpan.FromSeconds(5 + r.NextDouble() * 6)) { RepeatBehavior = RepeatBehavior.Forever });
        }
    }

    // ---- pictures of the pages
    void Shoot(string folder, string name)
    {
        FrameworkElement all = (FrameworkElement)window.Content;
        all.Measure(new Size(window.Width, window.Height)); all.Arrange(new Rect(0, 0, window.Width, window.Height)); all.UpdateLayout();
        RenderTargetBitmap b = new RenderTargetBitmap((int)window.Width, (int)window.Height, 96, 96, PixelFormats.Pbgra32);
        b.Render(all);
        PngBitmapEncoder png = new PngBitmapEncoder(); png.Frames.Add(BitmapFrame.Create(b));
        using (FileStream f = File.Create(Path.Combine(folder, name + ".png"))) png.Save(f);
    }

    void Pictures(string folder)
    {
        Directory.CreateDirectory(folder);
        Blossoms();
        string real = Assembly.GetExecutingAssembly().Location;  // any file that is there
        discs = new Dictionary<string, string>();
        Show("Setup"); Shoot(folder, "setup empty");
        Text("SetupNote").Text = "Samurai Warriors 2 (USA).iso: another game: Samurai Warriors 2.";
        discs["XL"] = real; UpdateSetup(); Text("DiscXL").Text = "Samurai Warriors - Xtreme Legends (USA).iso"; Shoot(folder, "setup one");
        discs["SW1"] = real; Text("SetupNote").Text = ""; UpdateSetup(); Text("DiscSW1").Text = "Samurai Warriors (USA).iso"; Text("DiscXL").Text = "Samurai Warriors - Xtreme Legends (USA).iso"; Shoot(folder, "setup");
        WorkPage(); SetBar(0.57); Rows(0.57, false); Text("WorkDetail").Text = "Building the game, part 88 of 176"; Text("WorkTime").Text = "about 2 min left"; NextTip(); Shoot(folder, "work");
        Failed("There are only 0.8 GB free on this drive. The game needs 1.5 GB. Make some room, or move the whole folder to another drive."); Shoot(folder, "stopped");
        Show("Home"); Text("HomeNote").Text = ""; Shoot(folder, "home");
    }
}
