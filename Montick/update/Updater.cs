using System;
using System.IO;
using System.Drawing;
using System.Threading.Tasks;
using System.IO.Compression;
using System.Diagnostics;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using System.Collections.Generic;

static class Updater {
    const string Channel = "https://descargas.montick.app/update/ppsspp/";
    const string Title = "Montick Infra";
    const int Limit = 128 * 1024 * 1024;

    static void Copy(Stream input, Stream output, long limit, Action<long> progress = null) {
        long received = 0;
        var buffer = new byte[65536];
        int count;
        while ((count = input.Read(buffer, 0, buffer.Length)) > 0) {
            limit -= count;
            if (limit < 0) throw new InvalidDataException();
            output.Write(buffer, 0, count);
            received += count;
            if (progress != null) progress(received);
        }
    }
    static void Get(string path, Stream output, int limit, Action<long,long> progress = null, CancellationToken stop = default(CancellationToken)) {
        var request = (HttpWebRequest)WebRequest.Create(Channel + path);
        request.AllowAutoRedirect = false;
        request.Timeout = request.ReadWriteTimeout = limit == Limit ? 30000 : 6000;
        using (stop.Register(request.Abort))
        using (var response = (HttpWebResponse)request.GetResponse()) {
            if (response.StatusCode != HttpStatusCode.OK) throw new IOException();
            long total = response.ContentLength;
            if (total > limit) throw new InvalidDataException();
            var clock = Stopwatch.StartNew();
            using (var input = response.GetResponseStream()) Copy(input, output, limit, delegate(long bytes) {
                stop.ThrowIfCancellationRequested();
                if (progress != null && (clock.ElapsedMilliseconds >= 100 || bytes == total)) {
                    progress(bytes, total);
                    clock.Restart();
                }
            });
        }
    }
    internal static int Verify(string manifest, out string hash) {
        string[] lines = manifest.Trim().Split('\n');
        string data = lines[0].TrimEnd('\r');
        if (lines.Length != 2 || !Regex.IsMatch(data, @"\Amontick-ppsspp-v1\|[1-9][0-9]{0,8}\|[a-f0-9]{64}\|[a-f0-9]{64}\z"))
            throw new InvalidDataException();
        using (var rsa = new RSACryptoServiceProvider()) {
            rsa.PersistKeyInCsp = false;
            rsa.ImportParameters(new RSAParameters { Modulus = Convert.FromBase64String(Build.Modulus), Exponent = new byte[]{1,0,1} });
            if (!rsa.VerifyData(Encoding.ASCII.GetBytes(data), "SHA256", Convert.FromBase64String(lines[1])))
                throw new InvalidDataException();
        }
        string[] fields = data.Split('|');
        hash = fields[2];
        return int.Parse(fields[1]);
    }
    static void CheckPath(string root, string name) {
        foreach (string part in name.Split('/')) {
            if (part.Length == 0 || part == "." || part.EndsWith(".") || part.EndsWith(" ") ||
                part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0) throw new InvalidDataException();
            root = Path.Combine(root, part);
            if ((Directory.Exists(root) || File.Exists(root)) && (File.GetAttributes(root) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException();
        }
    }
    internal static void Apply(string root, string temp, string hash, Action beforeInstall = null) {
        var files = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        long remaining = 256L*1024*1024;
        using (var input = File.OpenRead(Path.Combine(temp,"package.zip"))) {
            using (var sha = SHA256.Create()) {
                string digest = BitConverter.ToString(sha.ComputeHash(input)).Replace("-","").ToLowerInvariant();
                if (digest != hash) throw new InvalidDataException();
            }
            input.Position = 0;
            using (var zip = new ZipArchive(input, ZipArchiveMode.Read)) {
                foreach (var entry in zip.Entries) {
                    string name = entry.FullName;
                    if (name == "memstick/PSP/SYSTEM/ppsspp.ini") continue;
                    if (name != "PPSSPPWindows64.exe" && name != "MontickInfra.dll" && name != "MontickUpdate.exe" &&
                        name != "LICENSE.TXT" && name != "LEEME.txt" && !name.StartsWith("assets/", StringComparison.Ordinal))
                        throw new InvalidDataException();
                    CheckPath(root, name);
                    if (!seen.Add(name) || (remaining -= entry.Length) < 0) throw new InvalidDataException();
                    string staged = Path.Combine(temp, "new", name);
                    Directory.CreateDirectory(Path.GetDirectoryName(staged));
                    using (var src = entry.Open())
                    using (var dst = File.Open(staged, FileMode.CreateNew, FileAccess.Write))
                        Copy(src, dst, entry.Length);
                    files.Add(name);
                }
            }
        }
        if (!seen.Contains("PPSSPPWindows64.exe") || !seen.Contains("MontickInfra.dll") || !seen.Contains("MontickUpdate.exe") || !seen.Contains("assets/compat.ini"))
            throw new InvalidDataException();
        if (beforeInstall != null) beforeInstall();
        // Install the executable last. Keep rollback copies until the entire set is in place.
        files.Remove("PPSSPPWindows64.exe");
        files.Add("PPSSPPWindows64.exe");
        var changed = new Stack<string>();
        try {
            foreach (var name in files) {
                string dst = Path.Combine(root, name), old = Path.Combine(temp,"old",name);
                Directory.CreateDirectory(Path.GetDirectoryName(dst));
                if (File.Exists(dst)) {
                    Directory.CreateDirectory(Path.GetDirectoryName(old));
                    File.Move(dst, old);
                }
                changed.Push(name);
                File.Move(Path.Combine(temp,"new",name), dst);
            }
        } catch {
            foreach (var name in changed) {
                string dst = Path.Combine(root,name), old = Path.Combine(temp,"old",name);
                if (File.Exists(dst)) File.Delete(dst);
                if (File.Exists(old)) File.Move(old,dst);
            }
            throw;
        }
    }
    sealed class UpdateWindow : Form {
        readonly Label heading = new Label(), detail = new Label();
        readonly ProgressBar bar = new ProgressBar();
        readonly Button action = new Button(), later = new Button();
        readonly CancellationTokenSource stop = new CancellationTokenSource();
        bool running, installing, finished;

        public UpdateWindow(int revision, Process parent, string hash) {
            Text = Title + "  ·  PPSSPP";
            Font = new Font("Segoe UI", 10);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(464, 210);
            StartPosition = FormStartPosition.CenterScreen;
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            BackColor = Color.White;
            heading.SetBounds(24, 20, 420, 36);
            heading.Font = new Font(Font.FontFamily, 15, FontStyle.Bold);
            heading.ForeColor = Color.FromArgb(16, 64, 94);
            heading.Text = "Montick Infra r" + revision + " disponible";
            detail.SetBounds(24, 65, 416, 50);
            detail.Text = "Guarda tu partida y cierra PPSSPP para instalar la actualización. Se conservarán tus partidas y ajustes.";
            bar.SetBounds(24, 120, 416, 12);
            bar.Visible = false;
            later.SetBounds(185, 155, 120, 36);
            later.Text = "Más tarde";
            later.Click += delegate { Close(); };
            action.SetBounds(315, 155, 125, 36);
            action.Text = "Descargar";
            action.FlatStyle = FlatStyle.Flat;
            action.BackColor = Color.FromArgb(0, 101, 153);
            action.ForeColor = Color.White;
            action.Click += async delegate {
                if (running) { Close(); return; }
                if (finished) { Close(); return; }
                running = true;
                later.Visible = false;
                AcceptButton = null;
                CancelButton = action;
                action.Text = "Cancelar";
                heading.Text = "Descargando r" + revision;
                detail.Text = "Conectando con el servidor…";
                bar.Style = ProgressBarStyle.Marquee;
                bar.Visible = true;
                try {
                    await Task.Run(() => Install(revision, parent, hash));
                    heading.Text = "Montick Infra r" + revision + " instalado";
                    detail.Text = "Ya puedes volver a abrir PPSSPP.";
                } catch (Exception ex) {
                    if (!stop.IsCancellationRequested) {
                        heading.Text = "No se pudo actualizar";
                        detail.Text = ex is InvalidDataException ? "El paquete no superó la verificación. Vuelve a descargarlo." :
                            "Revisa tu conexión, cierra PPSSPP y vuelve a ejecutar MontickUpdate.exe.";
                    }
                } finally {
                    running = false;
                    finished = true;
                    bar.Visible = false;
                    action.Enabled = true;
                    action.Text = "Cerrar";
                    AcceptButton = action;
                    if (stop.IsCancellationRequested) Close();
                }
            };
            Controls.AddRange(new Control[]{heading, detail, bar, later, action});
            AcceptButton = action;
            CancelButton = later;
        }

        protected override void OnFormClosing(FormClosingEventArgs e) {
            if (running) {
                e.Cancel = true;
                if (!installing) {
                    action.Enabled = false;
                    detail.Text = "Cancelando descarga…";
                    stop.Cancel();
                }
            }
            base.OnFormClosing(e);
        }

        void ShowProgress(long bytes, long total) {
            Invoke((Action)delegate {
                if (stop.IsCancellationRequested) return;
                if (total > 0) {
                    bar.Style = ProgressBarStyle.Continuous;
                    int percent = (int)Math.Min(100, bytes * 100 / total);
                    // A downward step skips the native animation lag on fast transfers.
                    bar.Maximum = percent == 100 ? 101 : 100;
                    bar.Value = percent + 1;
                    bar.Value = percent;
                    bar.Maximum = 100;
                    detail.Text = string.Format("{0}%    ·    {1:N1} de {2:N1} MB", bar.Value, bytes/1e6, total/1e6);
                } else detail.Text = string.Format("{0:N1} MB descargados", bytes/1e6);
            });
        }

        void Install(int revision, Process parent, string hash) {
            string root = AppDomain.CurrentDomain.BaseDirectory;
            string stage = Path.Combine(root,".montick-"+Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage);
            try {
                using (var download = File.Open(Path.Combine(stage,"package.zip"),FileMode.CreateNew,FileAccess.Write))
                    Get(revision+"/windows-x64.zip",download,Limit,ShowProgress,stop.Token);
                stop.Token.ThrowIfCancellationRequested();
                Invoke((Action)delegate {
                    heading.Text = "Verificando la actualización";
                    detail.Text = "Comprobando los archivos descargados…";
                    bar.Style = ProgressBarStyle.Marquee;
                });
                Apply(root,stage,hash,delegate {
                    stop.Token.ThrowIfCancellationRequested();
                    if (parent != null && !parent.HasExited) {
                        Invoke((Action)delegate {
                            heading.Text = "Todo listo para instalar";
                            detail.Text = "Guarda tu partida y cierra PPSSPP. La instalación comenzará automáticamente.";
                            bar.Style = ProgressBarStyle.Continuous;
                            bar.Value = 100;
                        });
                        while (!parent.WaitForExit(250)) stop.Token.ThrowIfCancellationRequested();
                    }
                    foreach (var proc in Process.GetProcessesByName("PPSSPPWindows64")) {
                        using (proc) {
                            if (string.Equals(proc.MainModule.FileName, Path.Combine(root,"PPSSPPWindows64.exe"),StringComparison.OrdinalIgnoreCase))
                                throw new IOException();
                        }
                    }
                    Invoke((Action)delegate {
                        installing = true;
                        action.Enabled = false;
                        heading.Text = "Instalando actualización";
                        detail.Text = "Espera mientras se reemplazan los archivos.";
                        bar.Style = ProgressBarStyle.Marquee;
                    });
                    stop.Token.ThrowIfCancellationRequested();
                });
            } catch {
                if (Directory.Exists(Path.Combine(stage,"old"))) stage = null;
                throw;
            } finally {
                if (stage != null) {
                    try { Directory.Delete(stage,true); } catch (IOException) {} catch (UnauthorizedAccessException) {}
                }
            }
        }
    }
    [STAThread]
    static void Main(string[] args) {
        bool notify = args.Length == 0;
        using (var gate = new Mutex(false, @"Local\MontickInfraUpdate")) {
            try {
                if (!gate.WaitOne(0)) return;
                Process parent = notify ? null : Process.GetProcessById(int.Parse(args[0]));
                ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
                string hash;
                int revision;
                using (var manifest = new MemoryStream()) {
                    Get("latest.txt?t="+DateTimeOffset.UtcNow.ToUnixTimeSeconds(),manifest,4096);
                    revision = Verify(Encoding.ASCII.GetString(manifest.ToArray()),out hash);
                }
                if (revision <= Build.Revision) {
                    if (notify) MessageBox.Show("Ya tienes la versión más reciente (r"+Build.Revision+").",Title);
                    return;
                }
                Application.EnableVisualStyles();
                using (var dialog = new UpdateWindow(revision, parent, hash)) dialog.ShowDialog();
            } catch (Exception e) {
                if (notify) MessageBox.Show("No se pudo comprobar la actualización.\n"+e.Message,Title);
            }
        }
    }
}
