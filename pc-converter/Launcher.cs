// SPDX-License-Identifier: GPL-2.0-or-later
using System;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;
using System.Diagnostics;
using System.Windows.Forms;
class Launcher {
    static byte[] Payload() {
        using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("payload.zip")) {
            if (s == null) throw new Exception("Converter payload is missing.");
            using (MemoryStream b = new MemoryStream()) { s.CopyTo(b); return b.ToArray(); }
        }
    }
    static void Extract(byte[] payload, string folder) {
        Directory.CreateDirectory(folder);
        using (MemoryStream b = new MemoryStream(payload))
        using (ZipArchive zip = new ZipArchive(b, ZipArchiveMode.Read)) {
            string prefix = Path.GetFullPath(folder) + Path.DirectorySeparatorChar;
            foreach (ZipArchiveEntry entry in zip.Entries) {
                string target = Path.GetFullPath(Path.Combine(folder, entry.FullName));
                if (!target.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) throw new Exception("Unsafe internal payload path.");
                Directory.CreateDirectory(Path.GetDirectoryName(target));
                using (Stream input = entry.Open())
                using (FileStream output = new FileStream(target, FileMode.CreateNew, FileAccess.Write)) input.CopyTo(output);
            }
        }
    }
    [STAThread]
    static int Main(string[] args) {
        string scratch = null;
        int code = 1;
        bool selfTest = args.Length == 1 && args[0] == "--self-test";
        try {
            Console.Title = "Lintel Windows Converter - LOCAL";
            byte[] payload = Payload();
            using (SHA256 hash = SHA256.Create()) {
                string digest = BitConverter.ToString(hash.ComputeHash(payload)).Replace("-", "").ToLowerInvariant();
                if (digest != "PAYLOAD_SHA256_PLACEHOLDER") throw new Exception("Converter payload checksum failed.");
            }
            scratch = Path.Combine(Path.GetTempPath(), "LintelConverter-" + Guid.NewGuid().ToString("N"));
            Extract(payload, scratch);
            foreach (string name in new string[] { "Convert.ps1", "prepare_windows_local.ps1", "pack_windows_disk.py", "LICENSE" })
                if (!File.Exists(Path.Combine(scratch,name))) throw new Exception("Missing payload file: " + name);
            if (selfTest) { Console.WriteLine("PASS: embedded payload SHA-256, safe extraction and required files. No disks mounted or modified."); return 0; }
            Console.WriteLine("LOCAL Windows ARM64 ISO converter. No account, token or upload.");
            Console.WriteLine("Experimental: actual Windows provisioning and boot remain unverified.");
            Console.WriteLine("Requires Python 3.11+, administrator access and 40+ GB free disk space.");
            string powershell = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
            ProcessStartInfo start = new ProcessStartInfo(powershell, "-NoProfile -STA -ExecutionPolicy Bypass -File \"" + Path.Combine(scratch,"Convert.ps1") + "\"");
            start.UseShellExecute = false;
            using (Process process = Process.Start(start)) { process.WaitForExit(); code = process.ExitCode; }
        } catch (Exception e) { Console.WriteLine("ERROR: " + e.Message); }
        finally {
            if (scratch != null) { try { Directory.Delete(scratch,true); } catch {} }
            if (!selfTest) { Console.WriteLine("Press Enter to close."); Console.ReadLine(); }
        }
        return code;
    }
}
