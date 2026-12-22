using System;
using System.IO;
using System.Security.Cryptography;

static class Test {
    static void MustFail(Action action) {
        try {action();} catch (InvalidDataException) {return;} catch (IOException) {return;}
        throw new Exception("Unexpected acceptance");
    }
    static void Main(string[] args) {
        var root = AppDomain.CurrentDomain.BaseDirectory;
        string text = File.ReadAllText(args[0]);
        string hash;
        int revision = Updater.Verify(text,out hash);
        if (revision != Build.Revision) throw new Exception("Revision mismatch");
        MustFail(delegate {string ignored; Updater.Verify(text.Replace("|"+revision+"|","|999999999|"),out ignored);});
        string temp = Path.Combine(root,"stage");
        Directory.CreateDirectory(temp);
        File.Copy(args[1],Path.Combine(temp,"package.zip"));
        string config = Path.Combine(root,"memstick","PSP","SYSTEM","ppsspp.ini");
        Directory.CreateDirectory(Path.GetDirectoryName(config));
        File.WriteAllText(config,"keep me");
        string exe = Path.Combine(root,"PPSSPPWindows64.exe");
        File.WriteAllText(exe,"old");
        MustFail(delegate {Updater.Apply(root,temp,"invalid");});
        using (var locked = File.Open(exe,FileMode.Open,FileAccess.Read,FileShare.None))
            MustFail(delegate {Updater.Apply(root,temp,hash);});
        if(File.ReadAllText(exe)!="old" || File.ReadAllText(config)!="keep me" || File.Exists(Path.Combine(root,"MontickInfra.dll"))) throw new Exception("Rollback mismatch");
        var cancelled = Path.Combine(root,"cancelled");
        Directory.CreateDirectory(cancelled);
        File.Copy(args[1],Path.Combine(cancelled,"package.zip"));
        try {
            Updater.Apply(root,cancelled,hash,delegate { throw new OperationCanceledException(); });
            throw new Exception("Cancellation ignored");
        } catch (OperationCanceledException) {}
        if (File.ReadAllText(exe)!="old" || File.ReadAllText(config)!="keep me" || Directory.Exists(Path.Combine(cancelled,"old")))
            throw new Exception("Cancellation changed installed files");
        var second = Path.Combine(root,"second");
        Directory.CreateDirectory(second);
        File.Copy(args[1],Path.Combine(second,"package.zip"));
        Updater.Apply(root,second,hash);
        if(File.ReadAllText(config)!="keep me" || new FileInfo(exe).Length<1000000) throw new Exception("Installation mismatch");
        Console.WriteLine("PASS signature, altered manifest, bad hash, locked-file rollback, cancellation, self replacement, preserved memstick");
    }
}
