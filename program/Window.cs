// The window: window.xaml. Its pictures and letters are the games' own, read from the player's discs (Art.cs, setup/art.py). Two pages: Home (the
// title: Play, or how far the making of the game is) and Setup (the two discs). It looks into the discs with setup/discs.py, so there is one set of rules for what a right disc is.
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
using Swce;
using Path = System.IO.Path;

class MainWindow
{
    const string Web = "https://github.com/Senoka/SW1-Complete-Edition";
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
    bool searching, still, failed;
    string page = "Setup", about;
    DateTime started, buildingSince;
    double buildingFrom;
    string percent = "";
    string lastWord = "", wrong = "";
    StreamWriter log;
    readonly DispatcherTimer tips = new DispatcherTimer { Interval = TimeSpan.FromSeconds(8) };
    int tip;

    T Get<T>(string name) where T : class { return window.FindName(name) as T; }
    Words Text(string name) { return Get<Words>(name); }
    Button Knob(string name) { return Get<Button>(name); }
    Brush Colour(string name) { return (Brush)window.FindResource(name); }
    static Stream Piece(string name) { return Assembly.GetExecutingAssembly().GetManifestResourceStream(name); }

    // Puts the games' pictures and letters on, as far as they are there.
    void Dress()
    {
        Art.Load();
        foreach (string[] two in new[] { new[] { "Scene", "scene" }, new[] { "Officer", "officer" }, new[] { "Dusk", "dusk" }, new[] { "LogoXL", "logo-xl" }, new[] { "LogoSW1", "logo-sw1" },
                                         new[] { "On", "on" }, new[] { "Off", "off" }, new[] { "OnDim", "on-dim" }, new[] { "OffDim", "off-dim" } })
            window.Resources[two[0]] = Art.Picture(two[1]);
        foreach (string[] two in new[] { new[] { "Ink", "ink" }, new[] { "Glow", "glow" }, new[] { "Panel", "panel" }, new[] { "Slots", "slot" }, new[] { "Lit", "lit" } })
        {
            BitmapSource b = Art.Picture(two[1]);
            ImageBrush fill = b == null ? null : new ImageBrush(b);  // fills a place of any size
            if (fill != null && (two[1] == "slot" || two[1] == "lit"))  // these stand side by side
            { fill.TileMode = TileMode.Tile; fill.ViewportUnits = BrushMappingMode.Absolute; fill.Viewport = new Rect(0, 0, b.PixelWidth, b.PixelHeight); }
            window.Resources[two[0]] = fill;
        }
        window.Resources["Plain"] = Art.Lettered ? Visibility.Collapsed : Visibility.Visible;
        foreach (string k in Program.Keys) Text("Name" + k).Visibility = Art.Picture("logo-" + k.ToLowerInvariant()) == null ? Visibility.Visible : Visibility.Collapsed;
        if (Art.Picture("face") != null) window.Icon = Art.Picture("face");
        Again(window);
    }

    static void Again(DependencyObject from)  // every text is measured and drawn anew
    {
        Words w = from as Words;
        if (w != null) { w.InvalidateMeasure(); w.InvalidateVisual(); }
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(from); i++) Again(VisualTreeHelper.GetChild(from, i));
    }

    // Reads the pictures from the discs (once for each) and puts them on.
    void Fetch()
    {
        if (!File.Exists(Program.Python) || !File.Exists(Path.Combine(Program.Data, "discs.txt"))) return;
        Task.Factory.StartNew(() =>
        {
            ProcessStartInfo how = new ProcessStartInfo(Program.Python, "-I -X utf8 " + Program.Quote(Path.Combine(Program.SetupFolder, "art.py")) + " " + Program.Quote(Program.Data));
            how.UseShellExecute = false; how.CreateNoWindow = true;
            using (Process p = Process.Start(how)) p.WaitForExit();
            window.Dispatcher.BeginInvoke(new Action(Dress));
        });
    }

    public int Run(string[] args)
    {
        string pictures = args.Where(a => a.StartsWith("--pictures=")).Select(a => a.Substring(11)).FirstOrDefault();
        still = pictures != null;
        Application app = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        app.DispatcherUnhandledException += (s, e) => { MessageBox.Show(e.Exception.Message, Program.Name, MessageBoxButton.OK, MessageBoxImage.Warning); e.Handled = true; };
        window = (Window)XamlReader.Load(Piece("window.xaml"));
        about = "Version " + Program.Version + ". A fan project, not connected with KOEI TECMO or Sony. It plays from your own discs.";
        discs = Program.Discs();
        Get<CheckBox>("Full").IsChecked = File.Exists(FullFile);
        Wire(app);
        Dress();
        if (pictures != null) { Pictures(pictures); return 0; }
        if (Environment.GetEnvironmentVariable("PS2_WINDOW_BACK") == "1") window.ShowActivated = false;  // tests
        Show(Have("SW1") && Have("XL") ? "Home" : "Setup");
        Fetch();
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
        Knob("Play").Click += (s, e) => { if (Program.Built() && !Program.Newer() && !failed) Play(); else if (Have("SW1") && Have("XL")) Build(); else Show("Setup"); };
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
        Knob("Stop").Click += (s, e) => { StopBuild(); Show("Home"); };
        Knob("OpenLog").Click += (s, e) => { if (File.Exists(LogFile)) Process.Start("notepad.exe", Program.Quote(LogFile)); };
        RoutedEventHandler full = (s, e) =>
        {
            Directory.CreateDirectory(Program.Saves);
            if (Get<CheckBox>("Full").IsChecked == true) File.WriteAllText(FullFile, "The game starts in full screen while this file is here.\r\n"); else File.Delete(FullFile);
        };
        Get<CheckBox>("Full").Checked += full; Get<CheckBox>("Full").Unchecked += full;
        DragEventHandler over = (s, e) =>
        {
            bool files = e.Data.GetDataPresent(DataFormats.FileDrop) && build == null;
            e.Effects = files ? DragDropEffects.Copy : DragDropEffects.None; e.Handled = true;
            Get<Grid>("DropMark").Visibility = files ? Visibility.Visible : Visibility.Collapsed;
        };
        window.PreviewDragEnter += over; window.PreviewDragOver += over;
        window.PreviewDragLeave += (s, e) => Get<Grid>("DropMark").Visibility = Visibility.Collapsed;
        window.Drop += (s, e) =>
        {
            Get<Grid>("DropMark").Visibility = Visibility.Collapsed;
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

    void Show(string to)
    {
        page = to;
        foreach (string p in new[] { "Home", "Setup" }) Get<Grid>(p).Visibility = p == page ? Visibility.Visible : Visibility.Collapsed;
        if (page == "Setup") UpdateSetup(); else UpdateHome();
    }

    void Say(string status, string more, string colour) { Text("Status").Text = status; Text("More").Text = more; Text("Status").Ink = Colour(colour); }

    void UpdateHome()  // when nothing is being made
    {
        failed = false;
        bool built = Program.Built(), newer = Program.Newer();
        if (!built) Say("Both discs are here.", "Your PC makes the game from them, once: 1 to 10 minutes, 1.5 GB of space.", "Paper");
        else if (newer) Say("This is a newer version.", "Your saves and settings stay as they are.", "Paper");
        else Say("Ready to play.", "", "Paper");
        Buttons(!built ? "SET UP" : newer ? "UPDATE" : "PLAY", true, false);
        Knob("Play").Focus();
    }

    void Buttons(string first, bool can, bool making)
    {
        Knob("Play").Content = first; Knob("Play").IsEnabled = can; Knob("ToDiscs").IsEnabled = !making;
        Get<Grid>("Gauge").Visibility = making || failed ? Visibility.Visible : Visibility.Collapsed;
        Knob("Stop").Visibility = making ? Visibility.Visible : Visibility.Collapsed;
        Knob("OpenLog").Visibility = failed ? Visibility.Visible : Visibility.Collapsed;
        Knob("Shortcut").Visibility = making || failed || Program.Launched || !Program.Built() ? Visibility.Collapsed : Visibility.Visible;  // RecompLauncher makes its own
        if (!making) { Text("Small").Text = about; Text("Small").Ink = Colour("Quiet"); }
    }

    // ---- the discs
    void UpdateSetup()
    {
        foreach (string k in Program.Keys)
        {
            bool there = Have(k);
            Text("Disc" + k).Text = there ? "\u2713 " + Path.GetFileName(discs[k]) : searching ? "Looking..." : discs.ContainsKey(k) ? "No longer at " + discs[k] : "Still needed";
            Text("Disc" + k).ToolTip = there ? discs[k] : null;
            Text("Disc" + k).Ink = Colour(there ? "Good" : "Gold");
            Get<Image>("Logo" + k).Opacity = there ? 1 : 0.35;
        }
        bool all = Have("SW1") && Have("XL"), built = Program.Built(), newer = Program.Newer();
        Text("SetupHead").Text = all ? "Both discs are here" : Have("SW1") || Have("XL") ? "One more disc" : "Bring your two discs";
        Knob("Install").IsEnabled = all && !searching;
        Knob("Install").Content = !built ? "SET UP" : newer ? "UPDATE" : "MAKE AGAIN";
        Knob("SetupBack").Visibility = all ? Visibility.Visible : Visibility.Hidden;
        Text("SetupCost").Text = newer ? "Your saves and settings stay as they are." : built ? "The game is made already. This is only needed after an update."
            : "Your PC makes the game from your discs, once. That takes 1 to 10 minutes and 1.5 GB of space. Nothing is downloaded.";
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
        Fetch();
        if (page == "Setup" && !Program.Built() && Have("SW1") && Have("XL")) Show("Home");
    }

    // ---- making the game
    static string LogFile { get { return Path.Combine(Program.Logs, "setup.log"); } }

    void NextTip() { Text("Small").Text = Tips[tip++ % Tips.Length]; Text("Small").Ink = Colour("Gold"); }

    void SetBar(double far)
    {
        const int Lights = 63;
        percent = (int)Math.Floor(far * 100 + 0.001) + "%";
        Get<Grid>("Bar").Width = 16 * Math.Max(1, (int)(far * Lights + 0.001));
    }

    void WorkPage()
    {
        failed = false;
        Show("Home");
        Say("Reading your discs", "This is needed only once.", "Paper");
        SetBar(0); Buttons(Program.Newer() ? "UPDATE" : Program.Built() ? "PLAY" : "SET UP", false, true); NextTip();
    }

    void Build()
    {
        if (build != null) return;
        if (game != null) { Show("Home"); Say("The game is running.", "Close it first.", "Bad"); return; }
        WorkPage();
        started = DateTime.Now; buildingSince = DateTime.MinValue; lastWord = wrong = "";
        Directory.CreateDirectory(Program.Logs);
        log = new StreamWriter(LogFile, false, new UTF8Encoding(false)) { AutoFlush = true };
        log.WriteLine(Program.Name + " " + Program.Version + ", " + Environment.OSVersion + ", " + Environment.ProcessorCount + " threads");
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
        SetBar(far);
        string rest = "only once.";
        if (far >= 0.16 && far < 0.98)
        {
            if (buildingSince == DateTime.MinValue) { buildingSince = DateTime.Now; buildingFrom = far; }
            double took = (DateTime.Now - buildingSince).TotalSeconds, gone = far - buildingFrom;
            if (took > 8 && gone > 0.04)
            {
                double left = took / gone * (0.98 - far);
                rest = left < 50 ? "less than a minute left." : "about " + Math.Ceiling(left / 60) + " min left.";
            }
        }
        Say(m.Groups[2].Value, percent + ", " + rest, "Paper");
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
            discs = Program.Discs(); Dress(); Show("Home");
            int s = (int)(DateTime.Now - started).TotalSeconds;
            Say("Ready to play.", "Made" + (s < 5 ? "." : s < 100 ? " in " + s + " seconds." : " in " + Math.Round(s / 60.0) + " minutes."), "Paper");
            window.Activate();
            return;
        }
        Failed(wrong != "" ? wrong : lastWord != "" ? lastWord : "The setup stopped with code " + code + ".");
    }

    void Failed(string why)
    {
        failed = true;
        Say(why, "", "Bad");
        Buttons("TRY AGAIN", true, false);
        Text("Small").Text = "What is done already is kept.";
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
        Say("The game is running.", "", "Paper"); Knob("Play").IsEnabled = false;
        window.WindowState = WindowState.Minimized;
        DateTime since = DateTime.Now;
        Task.Factory.StartNew(() =>
        {
            mine.WaitForExit();
            window.Dispatcher.BeginInvoke(new Action(() =>
            {
                game = null; if (build == null && page == "Home") UpdateHome(); Knob("Play").IsEnabled = build == null;
                window.WindowState = WindowState.Normal;
                if (mine.ExitCode != 0 && (DateTime.Now - since).TotalSeconds < 30)
                    Say("The game closed right after it started. Updating the driver of the graphics card often helps. The log is in the saves folder, under logs.", "", "Bad");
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
        foreach (string[] two in new[] { new[] { "TargetPath", exe }, new[] { "WorkingDirectory", Program.Root }, new[] { "IconLocation", (File.Exists(Path.Combine(Art.Folder, "icon.ico")) ? Path.Combine(Art.Folder, "icon.ico") : exe) + ",0" } })
            link.GetType().InvokeMember(two[0], BindingFlags.SetProperty, null, link, new object[] { two[1] });
        link.GetType().InvokeMember("Save", BindingFlags.InvokeMethod, null, link, null);
        Say("There is a shortcut on your desktop now.", "", "Paper");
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
        string real = Assembly.GetExecutingAssembly().Location;  // any file that is there
        discs = new Dictionary<string, string>();
        Show("Setup"); Shoot(folder, "setup empty");
        Text("SetupNote").Text = "Samurai Warriors 2 (USA).iso: another game: Samurai Warriors 2.";
        discs["XL"] = real; UpdateSetup(); Text("DiscXL").Text = "\u2713 Samurai Warriors - Xtreme Legends (USA).iso"; Shoot(folder, "setup one");
        discs["SW1"] = real; Text("SetupNote").Text = ""; UpdateSetup(); Text("DiscSW1").Text = "\u2713 Samurai Warriors (USA).iso"; Text("DiscXL").Text = "\u2713 Samurai Warriors - Xtreme Legends (USA).iso"; Shoot(folder, "setup");
        Show("Home"); Shoot(folder, "title");
        WorkPage(); SetBar(0.57); Say("Building the game, part 88 of 176", "57%, about 2 min left.", "Paper"); NextTip(); Shoot(folder, "work");
        Failed("There are only 0.8 GB free on this drive. The game needs 1.5 GB. Make some room, or move the whole folder to another drive."); Shoot(folder, "stopped");
        failed = false; Say("Ready to play.", "", "Paper"); Buttons("PLAY", true, false); Knob("Shortcut").Visibility = Visibility.Visible; Shoot(folder, "home");
    }
}
