using System;
using System.IO;
using System.IO.Compression;
using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using System.Collections.Generic;
using System.Linq;
using System.Security.Cryptography;
using System.Reflection;
using Microsoft.Win32;

sealed class Deploy {
    public const string Native="dlvr/aa_native.txt", Method="dlvr/aa_method.txt";
    public const string Preset="dlvr/dlss_preset.txt", Core="LibOVRRT64_1.dll", Config="dlvr/ovr2xr.txt", Quality="dlvr/dlss_quality.txt";
    public const string Stable="0d4ff76f09488e46532cc5eba34dfdc0ccee9e13f1c3e60e36df79e64ca95381";
    public readonly string root, video, store, baseline, pending;
    public Action<string> report=delegate {};
    readonly Dictionary<string,byte[]> files=new Dictionary<string,byte[]>();
    public Deploy(string folder,string docs){
        if(!Valid(folder)||String.IsNullOrEmpty(docs)) throw new IOException("Sélectionnez le dossier Steam de Dying Light. Le dossier Documents doit être accessible.");
        root=Path.GetFullPath(folder);
        video=Path.Combine(docs,@"DyingLight\out\settings\video.scr");
        store=Path.Combine(root,".dlvr-portable-22");
        baseline=Path.Combine(store,"initial.txt");
        pending=Path.Combine(store,"operation.txt");
    }
    public static bool Valid(string p){
        return !String.IsNullOrWhiteSpace(p)&&File.Exists(Path.Combine(p,"DyingLightGame.exe"))&&File.Exists(Path.Combine(p,@"DW\Data0.pak"))&&File.Exists(Path.Combine(p,"steam_api64.dll"));
    }
    public bool CleanInstall(){
        if(File.Exists(baseline)||File.Exists(pending)||Directory.Exists(Target("dlvr")))return false;
        string original=Target("DW/Data3.pak");
        if(!File.Exists(original)||new FileInfo(original).Length!=132||
          !Convert.ToHexString(SHA1.HashData(File.ReadAllBytes(original))).Equals("2339ED5EC4D9B1BC2651E489EEF287B317AE72C9"))return false;
        using var pack=Assembly.GetExecutingAssembly().GetManifestResourceStream("payload");
        using var zip=new ZipArchive(pack,ZipArchiveMode.Read);
        return !zip.Entries.Any(e=>!e.FullName.StartsWith("@") && e.FullName!="DW/Data3.pak" && File.Exists(Target(e.FullName)));
    }
    public static string Find(){
        string steam=Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam","SteamPath","") as string;
        var dirs=new List<string>();
        if(!String.IsNullOrEmpty(steam)){
            dirs.Add(steam);
            string vdf=Path.Combine(steam,@"steamapps\libraryfolders.vdf");
            if(File.Exists(vdf))foreach(Match m in Regex.Matches(File.ReadAllText(vdf),"\"path\"\\s+\"([^\"]+)\"")) dirs.Add(m.Groups[1].Value.Replace(@"\\",@"\"));
        }
        foreach(var drive in DriveInfo.GetDrives())if(drive.DriveType==DriveType.Fixed)dirs.Add(Path.Combine(drive.Name,"SteamLibrary"));
        foreach(string dir in dirs){
            string acf=Path.Combine(dir,@"steamapps\appmanifest_239140.acf");
            if(!File.Exists(acf))continue;
            var m=Regex.Match(File.ReadAllText(acf),"\"installdir\"\\s+\"([^\"]+)\"");
            if(!m.Success)continue;
            string p=Path.Combine(dir,@"steamapps\common",m.Groups[1].Value);
            if(Valid(p))return Path.GetFullPath(p);
        }
        return "";
    }
    public static string Hash(Stream s){using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(s)).Replace("-","").ToLowerInvariant();}
    public static string Hash(byte[] b){using(var s=new MemoryStream(b))return Hash(s);}
    public static string Digest(string f){if(!File.Exists(f))return "-";using(var s=File.OpenRead(f))return Hash(s);}
    public string Target(string k){return k=="@video"?video:Path.Combine(root,k.Replace('/','\\'));}
    static void CheckPath(string p){
        for(string q=p;!String.IsNullOrEmpty(q);q=Path.GetDirectoryName(q)){
            if((File.Exists(q)||Directory.Exists(q))&&(File.GetAttributes(q)&FileAttributes.ReparsePoint)!=0)
                throw new IOException("Lien de dossier ou de fichier détecté. Vérifiez le chemin " + q);
        }
    }
    static void Closed(){
        foreach(string n in new[]{"DyingLightGame","DyingLightVR_Launcher"})
            if(Process.GetProcessesByName(n).Length!=0)throw new IOException("Fermez le jeu et le lanceur d’origine avant de continuer.");
    }
    public static byte[] Resource(string one,Dictionary<string,byte[]> all){
        using(var s=Assembly.GetExecutingAssembly().GetManifestResourceStream("payload")){
            if(Hash(s)!=Seal.Hash)throw new IOException("Contenu du lanceur endommagé.");
            s.Position=0;
            using(var z=new ZipArchive(s,ZipArchiveMode.Read)){
                foreach(var e in z.Entries){
                    if(one!=null ? e.FullName!=one : e.FullName.StartsWith("@")&&e.FullName!="@video")continue;
                    using(var input=e.Open())using(var buf=new MemoryStream()){
                        input.CopyTo(buf);
                        if(one!=null)return buf.ToArray();
                        all.Add(e.FullName,buf.ToArray());
                    }
                }
            }
        }
        if(one!=null)throw new IOException("Ressource manquante.");
        return null;
    }
    public static string Set(string t,string key,string v){
        string pat=@"(?m)^[ \t]*"+key+@"[ \t]*=[^\r\n]*";
        return Regex.IsMatch(t,pat)?Regex.Replace(t,pat,key+"="+v):t+"\r\n"+key+"="+v+"\r\n";
    }
    public static string Get(string t,string key,string fallback){
        var m=Regex.Match(t,@"(?m)^[ \t]*"+key+@"[ \t]*=([^\r\n]+)");
        return m.Success?m.Groups[1].Value.Trim():fallback;
    }
    void Configure(int scale,int quality,bool afw){
        var enc=Encoding.GetEncoding(28591);
        string t=enc.GetString(File.Exists(Target(Config))?File.ReadAllBytes(Target(Config)):files[Config]);
        t=Set(t,"render_scale",(scale/100.0).ToString("0.00",System.Globalization.CultureInfo.InvariantCulture));
        t=Set(t,"afw_enable","0");
        t=Set(t,"afw_alt_eye","0");
        t=Set(t,"mirror","0");
        t=Set(t,"submit_drawn_image","1");
        foreach(var k in new[]{"mirror","texture_aniso","lod_override","lod_objects_range","lod_mesh_cull_size","stream_budget_mb","stream_budget_reserve_mb"}){
            string value=Get(enc.GetString(files[Config]),k,"");
            if(value!="")t=Set(t,k,value);
        }
        files[Config]=enc.GetBytes(t);
        files[Native]=quality==0?Encoding.ASCII.GetBytes("smaa2\r\n"):null;
        files[Method]=Encoding.ASCII.GetBytes(quality==0?"none\r\n":"dlss\r\n");
        files[Quality]=Encoding.ASCII.GetBytes((quality==0?3:quality)+"\r\n");
        if(File.Exists(video)){
            string v=enc.GetString(File.ReadAllBytes(video));
            foreach(string item in new[]{"OculusEnabled()","VSync(0)","MotionBlur(0)"}){
                string pat=@"(?m)^[ \t]*"+item.Split('(')[0]+@"\([^\r\n]*";
                v=Regex.IsMatch(v,pat)?Regex.Replace(v,pat,item):v+"\r\n"+item+"\r\n";
            }
            files["@video"]=enc.GetBytes(v);
        }
    }
    static void Write(string file,byte[] b){
        Directory.CreateDirectory(Path.GetDirectoryName(file));
        string tmp=Path.Combine(Path.GetDirectoryName(file),Path.GetRandomFileName());
        try{
            using(var stream=new FileStream(tmp,FileMode.CreateNew,FileAccess.Write)){stream.Write(b,0,b.Length);stream.Flush(true);}
            if(File.Exists(file))File.Replace(tmp,file,null);else File.Move(tmp,file);
        }finally{if(File.Exists(tmp))File.Delete(tmp);}
    }
    Dictionary<string,string> Snapshot(){
        var data=new Dictionary<string,string>();
        foreach(string k in files.Keys){
            string f=Target(k),h=Digest(f);
            if(h!="-"){
                string copy=Path.Combine(store,h);
                CheckPath(copy);
                if(!File.Exists(copy))Write(copy,File.ReadAllBytes(f));
                if(Digest(copy)!=h)throw new IOException("Sauvegarde non vérifiée pour "+k);
            }
            data[k]=h;
        }
        return data;
    }
    void Save(string p,Dictionary<string,string> data){
        Write(p,Encoding.UTF8.GetBytes(video+"\n"+String.Join("\n",data.Select(k=>k.Value+" "+k.Key))));
    }
    Dictionary<string,string> Read(string path){
        string[] lines=File.ReadAllLines(path);
        bool legacy=lines.Length==files.Count;
        if((!legacy && lines.Length!=files.Count+1)||lines[0]!=video)throw new IOException("Sauvegarde incomplète ou liée à un autre dossier Documents.");
        var data=new Dictionary<string,string>();
        foreach(string l in lines.Skip(1)){
            int pos=l.IndexOf(' ');
            string k=l.Substring(pos+1),h=l.Substring(0,pos);
            if(!files.ContainsKey(k)||!Regex.IsMatch(h,"^(-|[0-9a-f]{64})$"))throw new IOException("Index de sauvegarde invalide.");
            if(h!="-"){
                string f=Path.Combine(store,h);
                CheckPath(f);
                if(Digest(f)!=h)throw new IOException("Sauvegarde corrompue pour "+k);
            }
            data.Add(k,h);
        }
        if(legacy && data.ContainsKey(Native))throw new IOException("Index incomplet.");
        return data;
    }
#if TEST
    public int failAt=-1;
#endif
    void Apply(Dictionary<string,string> wanted,Dictionary<string,string> before){
        int i=0;
        foreach(var kv in wanted){
            string f=Target(kv.Key),h=kv.Value;
            string current=Digest(f);
            if(current==h)continue;
            if(before!=null&&before[kv.Key]!=current)throw new IOException("Fichier changé pendant la copie "+kv.Key);
            Closed();
            report("Écriture de "+kv.Key);
            if(h=="-")File.Delete(f);
            else Write(f,files[kv.Key]!=null && Hash(files[kv.Key])==h?files[kv.Key]:File.ReadAllBytes(Path.Combine(store,h)));
            if(Digest(f)!=h)throw new IOException("Échec du contrôle de "+kv.Key);
            ++i;
#if TEST
            if(i==failAt){failAt=-1;throw new IOException("test interruption");}
#endif
        }
    }
    public void Run(bool restore,int scale,int quality,bool afw,int preset=11){
        if(quality<0||quality>4)throw new ArgumentOutOfRangeException(nameof(quality));
        if(preset!=11 && preset!=13)throw new ArgumentException("Preset DLSS invalide.");
        string initialNv=Path.Combine(store,"nv-initial.txt"), pendingNv=Path.Combine(store,"nv-pending.txt");
        CheckPath(initialNv);CheckPath(pendingNv);
        Closed();
        report("Contrôle du pack embarqué…");
        files.Clear();Resource(null,files);
        if(files.Count!=Seal.Count||Hash(files[Core])!=Stable)throw new IOException("Profil V2.4 invalide.");
        files.Add(Native,null);
        foreach(string k in files.Keys)CheckPath(Target(k));
        CheckPath(store);CheckPath(pending);CheckPath(baseline);
        Directory.CreateDirectory(store);
        if(File.Exists(pending)){
            report("Récupération de l’opération interrompue…");
            Apply(Read(pending),null);
            if(File.Exists(pendingNv))NvPreset.Set(int.Parse(File.ReadAllText(pendingNv)));
            File.Delete(pending);File.Delete(pendingNv);
            return;
        }
        if(!restore){
            Configure(scale,quality,afw);
            files[Preset]=Encoding.ASCII.GetBytes(preset+"\r\n");
        }
        report("Vérification et sauvegarde des fichiers actuels…");
        var target=restore?Read(baseline):files.ToDictionary(x=>x.Key,x=>x.Value==null?"-":Hash(x.Value));
        var prior=File.Exists(baseline)&&!restore?Read(baseline):null;
        var old=Snapshot();
        if(!File.Exists(baseline))Save(baseline,old);
        else if(prior!=null&&!prior.ContainsKey(Native)){
            prior.Add(Native,old[Native]);
            Save(baseline,prior);
        }
        bool nv=restore?File.Exists(initialNv):quality!=0;
        int previous=nv?NvPreset.Read():0;
        if(nv&&!File.Exists(initialNv))Write(initialNv,Encoding.ASCII.GetBytes(previous.ToString()));
        int desired=restore&&nv?int.Parse(File.ReadAllText(initialNv)):preset;
        if(nv)Write(pendingNv,Encoding.ASCII.GetBytes(previous.ToString()));
        else File.Delete(pendingNv);
        Save(pending,old);
        try{
            Apply(target,old);
            Closed();
            if(nv)NvPreset.Set(desired);
            File.Move(pending,Path.Combine(store,"avant-"+Guid.NewGuid().ToString("N")+".txt"));
        }catch{
            report("Annulation des modifications…");
            Apply(old,null);if(nv)NvPreset.Set(previous);File.Delete(pending);File.Delete(pendingNv);throw;
        }
        File.Delete(pendingNv);
        if(restore)File.Delete(initialNv);
        if(restore)File.Move(baseline,Path.Combine(store,"restaure-"+Guid.NewGuid().ToString("N")+".txt"));
    }
}
