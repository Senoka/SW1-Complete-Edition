// "Samurai Warriors Complete Edition.exe": the one program of the download.
//
//   (nothing)                                the window (Window.cs): takes the discs, has the game made, starts it
//   <image or folder>...                     the window, with these looked at (what is dropped onto the program arrives like this)
//   --prepare [--sw1=<image>] [--xl=<image>] makes the game without a window; prints "progress 0.4 text" (RecompLauncher's setup step)
//   --play [--sw1=...] [--xl=...] [more]     starts the game at once and ends with it; everything else is handed to the game (--fullscreen)
//   --pictures=<folder>                      a picture of every page of the window, for the README and for tests; no window opens
//
// What it writes goes into one folder: recompdata beside this program, or the one RecompLauncher names (RECOMPLAUNCHER_DATA). Built with the C#
// compiler that is part of Windows (packaging/make_release.py), so C# 5 only.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

[assembly: AssemblyTitle("Samurai Warriors Complete Edition")]
[assembly: AssemblyProduct("Samurai Warriors Complete Edition")]
[assembly: AssemblyDescription("Samurai Warriors and Xtreme Legends as one native game, made from your own discs")]

static class Program
{
    public const string Name = "Samurai Warriors Complete Edition";
    static readonly Version number = Assembly.GetExecutingAssembly().GetName().Version;
    public static readonly string Version = number.ToString(number.Build > 0 ? 3 : 2);  // 1.3 or 1.3.1
    public static readonly string Root = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
    public static readonly bool Launched = Environment.GetEnvironmentVariable("RECOMPLAUNCHER") == "1";
    public static readonly string Data = Full(Environment.GetEnvironmentVariable("RECOMPLAUNCHER_DATA")) ?? Path.Combine(Root, "recompdata");
    public static readonly string Game = Path.Combine(Data, "game"), Saves = Path.Combine(Data, "saves"), Logs = Path.Combine(Data, "logs");
    public static readonly string Python = Path.Combine(Root, @"tools\portable\python\python.exe"), SetupFolder = Path.Combine(Root, "setup");
    public static readonly string[] Keys = { "SW1", "XL" };
    static readonly UTF8Encoding Utf8 = new UTF8Encoding(false);

    static string Full(string path) { return string.IsNullOrEmpty(path) ? null : Path.GetFullPath(path).TrimEnd('\\'); }
    public static string Quote(string word) { return "\"" + word.TrimEnd('\\') + "\""; }

    [STAThread]
    static int Main(string[] args)
    {
        if (args.Contains("--prepare")) return Prepare(args.Where(a => a != "--prepare"));
        if (args.Contains("--play")) return Play(args.Where(a => a != "--play"));
        return Show(args);
    }

    // The window's code (WPF) is only loaded when it is needed: the two others then also run where it is missing, as in Proton.
    [MethodImpl(MethodImplOptions.NoInlining)]
    static int Show(string[] args) { return new MainWindow().Run(args); }

    // ---- the setup, setup/setup.py
    public static ProcessStartInfo Setup(IEnumerable<string> words)
    {
        ProcessStartInfo how = new ProcessStartInfo(Python, "-I -X utf8 " + Quote(Path.Combine(SetupFolder, "setup.py")) + " " + string.Join(" ", words.Select(Quote)));
        how.WorkingDirectory = Root; how.UseShellExecute = false; how.CreateNoWindow = true;
        how.RedirectStandardOutput = how.RedirectStandardError = true;
        how.StandardOutputEncoding = how.StandardErrorEncoding = Utf8;
        how.EnvironmentVariables["RECOMPLAUNCHER_DATA"] = Data;
        return how;
    }

    static int Prepare(IEnumerable<string> words)
    {
        Stream plain = Console.OpenStandardOutput();
        object one = new object();
        Action<string> say = line =>
        {
            if (line == null) return;
            byte[] bytes = Utf8.GetBytes(line + "\n");
            lock (one) { try { plain.Write(bytes, 0, bytes.Length); plain.Flush(); } catch (IOException) { } }
        };
        if (!File.Exists(Python)) { say("A part of the download is missing. Unpack the whole zip file again."); return 1; }
        using (Process p = new Process { StartInfo = Setup(words) })
        {
            p.OutputDataReceived += (s, e) => say(e.Data);
            p.ErrorDataReceived += (s, e) => say(e.Data);
            p.Start(); p.BeginOutputReadLine(); p.BeginErrorReadLine(); p.WaitForExit();
            return p.ExitCode;
        }
    }

    // ---- the discs, <data>/discs.txt
    public static Dictionary<string, string> Discs()
    {
        Dictionary<string, string> found = new Dictionary<string, string>();
        string file = Path.Combine(Data, "discs.txt");
        if (File.Exists(file))
            foreach (string line in File.ReadAllLines(file, Utf8))
            {
                string[] two = line.Split(new[] { '=' }, 2);
                if (two.Length == 2 && Keys.Contains(two[0])) found[two[0]] = two[1].Replace('/', '\\');
            }
        return found;
    }

    public static bool Built() { return File.Exists(Path.Combine(Game, "ps2run.exe")) && File.Exists(Path.Combine(Game, "made.txt")); }

    public static bool Newer()  // a newer download was unpacked over the one the game was made with
    {
        string now = Path.Combine(Root, @"engine\ready\made.txt");
        return Built() && File.Exists(now) && !File.ReadAllText(Path.Combine(Game, "made.txt")).StartsWith(File.ReadAllText(now).Trim());
    }

    // ---- the game
    public static ProcessStartInfo GameStart(IEnumerable<string> words, out string problem)
    {
        problem = null;
        Dictionary<string, string> discs = Discs();
        List<string> more = new List<string>();
        foreach (string word in words)
        {
            string key = Keys.FirstOrDefault(k => word.StartsWith("--" + k.ToLowerInvariant() + "=", StringComparison.OrdinalIgnoreCase));
            if (key == null) { more.Add(word); continue; }
            string path = word.Substring(key.Length + 3);
            if (Path.GetExtension(path).ToLowerInvariant() == ".iso") discs[key] = path;  // a .chd became an .iso in the setup, and discs.txt says where
        }
        if (!Built()) { problem = "The game is not set up yet."; return null; }
        foreach (string key in Keys)
            if (!discs.ContainsKey(key) || !File.Exists(discs[key])) { problem = "This disc image is not there any more: " + (discs.ContainsKey(key) ? discs[key] : key); return null; }
        if (Environment.GetEnvironmentVariable("RECOMPLAUNCHER_MODE") == "bigpicture" && !more.Contains("--fullscreen")) more.Add("--fullscreen");
        Directory.CreateDirectory(Saves);
        string[] line = { Path.Combine(Game, "SLUS_210.80"), "--disc", discs["XL"], "--second-disc", discs["SW1"], "--window", "--game-dir", Game, "--memcard", Path.Combine(Saves, "swce.ps2"),
                          "--patches", Path.Combine(Game, "patches.txt"), "--widescreen", "--widescreen-patches", Path.Combine(Game, "screen.txt"), "--no-record" };
        ProcessStartInfo how = new ProcessStartInfo(Path.Combine(Game, "ps2run.exe"), string.Join(" ", line.Concat(more).Select(Quote)));
        how.WorkingDirectory = Game; how.UseShellExecute = false;
        how.EnvironmentVariables["PS2_WINDOW_TITLE"] = Name;
        how.EnvironmentVariables["PS2_NO_DEINTERLACE"] = "1";  // the change "No interlacing" is in the game: pictures are shown as they are
        how.EnvironmentVariables["PS2_VU_CXX"] = Path.Combine(Root, @"tools\portable\llvm-mingw\bin\clang++.exe");  // for code met for the first time while playing
        return how;
    }

    static int Play(IEnumerable<string> words)
    {
        string problem;
        ProcessStartInfo how = GameStart(words, out problem);
        if (how == null) { Console.Error.WriteLine(problem); return Built() ? 20 : 21; }
        using (Process p = Process.Start(how)) { p.WaitForExit(); return p.ExitCode; }
    }
}

// Everything started for the setup ends with it (or with this program), however that comes about.
class Group : IDisposable
{
    [StructLayout(LayoutKind.Sequential)]
    struct Basic { public long a, b; public uint Flags; public UIntPtr c, d; public uint e; public UIntPtr f; public uint g, h; }
    [StructLayout(LayoutKind.Sequential)]
    struct Limits { public Basic Basic; public ulong a, b, c, d, e, f; public UIntPtr g, h, i, j; }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateJobObject(IntPtr a, string name);
    [DllImport("kernel32.dll")] static extern bool SetInformationJobObject(IntPtr job, int kind, ref Limits info, int size);
    [DllImport("kernel32.dll")] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] static extern uint SetThreadExecutionState(uint state);
    IntPtr job;

    public Group(Process p)
    {
        job = CreateJobObject(IntPtr.Zero, null);
        Limits l = new Limits();
        l.Basic.Flags = 0x2000;  // the end of the job is the end of all in it
        SetInformationJobObject(job, 9, ref l, Marshal.SizeOf(l));
        AssignProcessToJobObject(job, p.Handle);
    }

    public void Dispose() { if (job != IntPtr.Zero) CloseHandle(job); job = IntPtr.Zero; }
    public static void Awake(bool on) { SetThreadExecutionState(on ? 0x80000001u : 0x80000000u); }  // the PC does not go to sleep over the setup
}
