using System;
using System.IO;
using System.Runtime.InteropServices;

internal static class NvPreset {
#if TEST
    internal static int current=11;
    internal static int Read(){return current;}
    internal static void Set(int value){current=value;}
#else
    [DllImport("nvapi64.dll", EntryPoint="nvapi_QueryInterface",ExactSpelling=true)]
    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    static extern IntPtr Query(uint id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    delegate int Fn(IntPtr a,IntPtr b,IntPtr c,IntPtr d);
    static int Call(uint id,IntPtr a=default,IntPtr b=default,IntPtr c=default,IntPtr d=default){
        var ptr=Query(id);
        if(ptr==IntPtr.Zero)throw new IOException("Fonction NVAPI indisponible.");
        int status=Marshal.GetDelegateForFunctionPointer<Fn>(ptr)(a,b,c,d);
        if(status!=0)throw new IOException($"Profil NVIDIA Dying Light indisponible (NVAPI {id:X8}, code {status}).");
        return status;
    }
    const int Setting=0x10e41df3;
    static readonly object Gate=new object();
    internal static int Read()=>Access(null);
    internal static void Set(int value)=>Access(value);
    static int Access(int? desired){
        lock(Gate){
            IntPtr h=IntPtr.Zero, profile=IntPtr.Zero;
            IntPtr mem=Marshal.AllocHGlobal(12320),name=Marshal.StringToHGlobalUni("Dying Light".PadRight(2047,'\0'));
            bool init=false;
            try{
                Call(0x0150e828);init=true;
                Call(0x0694d52e,mem); h=Marshal.ReadIntPtr(mem);
                Call(0x375dbd6b,h);
                Call(0x7e4a9a0b,h,name,mem);profile=Marshal.ReadIntPtr(mem);
                int Current(){
                    Marshal.Copy(new byte[12320],0,mem,12320);
                    Marshal.WriteInt32(mem,65536+12320);
                    Call(0x73bf8338,h,profile,(IntPtr)Setting,mem);
                    if(Marshal.ReadInt32(mem,4104)!=0)throw new IOException("Format NVIDIA inconnu.");
                    if(Marshal.ReadInt32(mem,4108)!=0 || Marshal.ReadInt32(mem,4112)!=0)return -1;
                    return Marshal.ReadInt32(mem,8220);
                }
                int current=Current();
                if(!desired.HasValue||current==desired.Value)return current;
                if(desired==-1) Call(0xe4a26362,h,profile,(IntPtr)Setting);
                else{
                    Marshal.WriteInt32(mem,4108,0);
                    Marshal.WriteInt32(mem,4112,0);
                    Marshal.WriteInt32(mem,8220,desired.Value);
                    Call(0x577dd202,h,profile,mem);
                }
                Call(0xfcbc7e14,h);
                Call(0x375dbd6b,h);
                Call(0x7e4a9a0b,h,name,mem);profile=Marshal.ReadIntPtr(mem);
                if(Current()!=desired.Value)throw new IOException("Le pilote NVIDIA n'a pas retenu le preset.");
                return desired.Value;
            }finally{
                Marshal.FreeHGlobal(name);Marshal.FreeHGlobal(mem);
                if(h!=IntPtr.Zero)try{Call(0xdad9cff8,h);}catch{}
                if(init)try{Call(0xd22bdd7e);}catch{}
            }
        }
    }
#endif
}