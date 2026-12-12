# Read-only probe of USB HID joysticks (Taranis / EdgeTX / OpenTX): prints the HID report descriptor
# (axes, buttons, hats) and watches live values so you can see exactly which switches reach the PC.
# Does not grab the device exclusively and does not touch Unreal.
#
#   powershell -ExecutionPolicy Bypass -File D:\Code\SentientFPV\unreal\SentientFPV\scripts\Taranis-Probe.ps1 -Seconds 15
#
# While it runs, flip EVERY switch and move every stick / pot. At the end it lists what moved.
param(
    [int]$Seconds = 15,
    [string]$Vid = ""      # e.g. 0483 to only show the Taranis
)

$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class HidProbe
{
    [StructLayout(LayoutKind.Sequential)] struct RAWINPUTDEVICELIST { public IntPtr hDevice; public uint dwType; }
    [StructLayout(LayoutKind.Explicit, Size = 32)] struct RID_DEVICE_INFO
    {
        [FieldOffset(0)] public uint cbSize;
        [FieldOffset(4)] public uint dwType;
        [FieldOffset(8)] public uint dwVendorId;
        [FieldOffset(12)] public uint dwProductId;
        [FieldOffset(16)] public uint dwVersionNumber;
        [FieldOffset(20)] public ushort usUsagePage;
        [FieldOffset(22)] public ushort usUsage;
    }
    [StructLayout(LayoutKind.Sequential)] struct HIDP_CAPS
    {
        public ushort Usage, UsagePage, InputReportByteLength, OutputReportByteLength, FeatureReportByteLength;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 17)] public ushort[] Reserved;
        public ushort NumberLinkCollectionNodes, NumberInputButtonCaps, NumberInputValueCaps, NumberInputDataIndices,
            NumberOutputButtonCaps, NumberOutputValueCaps, NumberOutputDataIndices,
            NumberFeatureButtonCaps, NumberFeatureValueCaps, NumberFeatureDataIndices;
    }
    [StructLayout(LayoutKind.Explicit, Size = 72)] struct HIDP_CAPS_ELEM
    {
        [FieldOffset(0)] public ushort UsagePage;
        [FieldOffset(2)] public byte ReportID;
        [FieldOffset(6)] public ushort LinkCollection;
        [FieldOffset(12)] public byte IsRange;
        [FieldOffset(18)] public ushort BitSize_Value;   // value caps only
        [FieldOffset(20)] public ushort ReportCount_Value;
        [FieldOffset(40)] public int LogicalMin_Value;
        [FieldOffset(44)] public int LogicalMax_Value;
        [FieldOffset(56)] public ushort UsageMin;        // or Usage when !IsRange
        [FieldOffset(58)] public ushort UsageMax;
    }

    [DllImport("user32.dll")] static extern uint GetRawInputDeviceList([Out] RAWINPUTDEVICELIST[] list, ref uint num, uint size);
    [DllImport("user32.dll", EntryPoint = "GetRawInputDeviceInfoW", CharSet = CharSet.Unicode, SetLastError = true)] static extern uint GetRawInputDeviceInfo(IntPtr h, uint cmd, IntPtr data, ref uint size);
    [DllImport("hid.dll")] static extern int HidP_GetCaps(IntPtr pp, out HIDP_CAPS caps);
    [DllImport("hid.dll")] static extern int HidP_GetValueCaps(int type, [Out] HIDP_CAPS_ELEM[] caps, ref ushort len, IntPtr pp);
    [DllImport("hid.dll")] static extern int HidP_GetButtonCaps(int type, [Out] HIDP_CAPS_ELEM[] caps, ref ushort len, IntPtr pp);
    [DllImport("hid.dll")] static extern int HidP_GetUsageValue(int type, ushort page, ushort link, ushort usage, out uint val, IntPtr pp, byte[] report, uint reportLen);
    [DllImport("hid.dll")] static extern int HidP_GetUsages(int type, ushort page, ushort link, [Out] ushort[] usages, ref uint usageLen, IntPtr pp, byte[] report, uint reportLen);
    [DllImport("hid.dll")] static extern bool HidD_GetInputReport(IntPtr h, byte[] buf, uint len);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateFile(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [StructLayout(LayoutKind.Sequential)] struct OVERLAPPED { public IntPtr Internal, InternalHigh; public uint Offset, OffsetHigh; public IntPtr hEvent; }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool ReadFile(IntPtr h, IntPtr buf, uint n, out uint read, ref OVERLAPPED ov);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateEvent(IntPtr a, bool manual, bool init, string name);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll")] static extern bool GetOverlappedResult(IntPtr h, ref OVERLAPPED ov, out uint n, bool wait);
    [DllImport("kernel32.dll")] static extern bool CancelIo(IntPtr h);

    // Wait up to timeoutMs for the radio's next input report (the endpoint it streams on).
    static bool ReadStreamed(IntPtr h, IntPtr ev, IntPtr ub, byte[] rep, int timeoutMs)
    {
        OVERLAPPED ov = new OVERLAPPED(); ov.hEvent = ev; uint n = 0;
        bool r = ReadFile(h, ub, (uint)rep.Length, out n, ref ov);
        if (!r)
        {
            if (Marshal.GetLastWin32Error() != 997) return false; // not ERROR_IO_PENDING
            if (WaitForSingleObject(ev, (uint)timeoutMs) != 0)
            {
                CancelIo(h);
                GetOverlappedResult(h, ref ov, out n, true);
                return false;
            }
            if (!GetOverlappedResult(h, ref ov, out n, false)) return false;
        }
        if (n == 0) return false;
        Marshal.Copy(ub, rep, 0, rep.Length);
        return true;
    }

    const uint RIDI_PREPARSEDDATA = 0x20000005, RIDI_DEVICENAME = 0x20000007, RIDI_DEVICEINFO = 0x2000000b;

    class Ctl { public string Kind; public ushort Page, Usage; public int Lo, Hi; public uint Min = uint.MaxValue, Max; public bool Moved; public int Bits; }

    static string Name(ushort page, ushort usage)
    {
        if (page == 1)
        {
            switch (usage)
            {
                case 0x30: return "X"; case 0x31: return "Y"; case 0x32: return "Z"; case 0x33: return "Rx"; case 0x34: return "Ry";
                case 0x35: return "Rz"; case 0x36: return "Slider"; case 0x37: return "Dial"; case 0x38: return "Wheel"; case 0x39: return "Hat";
            }
        }
        return string.Format("page{0:X}/usage{1:X}", page, usage);
    }

    public static void Run(int seconds, string vidFilter)
    {
        uint n = 0;
        GetRawInputDeviceList(null, ref n, (uint)Marshal.SizeOf(typeof(RAWINPUTDEVICELIST)));
        RAWINPUTDEVICELIST[] list = new RAWINPUTDEVICELIST[n];
        GetRawInputDeviceList(list, ref n, (uint)Marshal.SizeOf(typeof(RAWINPUTDEVICELIST)));
        int found = 0;
        for (int d = 0; d < n; d++)
        {
            if (list[d].dwType != 2) continue; // RIM_TYPEHID
            uint sz = (uint)Marshal.SizeOf(typeof(RID_DEVICE_INFO));
            IntPtr pi = Marshal.AllocHGlobal((int)sz);
            RID_DEVICE_INFO info = new RID_DEVICE_INFO(); info.cbSize = sz;
            Marshal.StructureToPtr(info, pi, false);
            GetRawInputDeviceInfo(list[d].hDevice, RIDI_DEVICEINFO, pi, ref sz);
            info = (RID_DEVICE_INFO)Marshal.PtrToStructure(pi, typeof(RID_DEVICE_INFO));
            Marshal.FreeHGlobal(pi);
            if (info.usUsagePage != 1 || (info.usUsage != 4 && info.usUsage != 5)) continue; // joystick / gamepad only
            string vid = info.dwVendorId.ToString("X4");
            if (vidFilter.Length > 0 && !vid.Equals(vidFilter, StringComparison.OrdinalIgnoreCase)) continue;

            uint len = 0;
            GetRawInputDeviceInfo(list[d].hDevice, RIDI_DEVICENAME, IntPtr.Zero, ref len);
            IntPtr pn = Marshal.AllocHGlobal((int)len * 2 + 2);
            GetRawInputDeviceInfo(list[d].hDevice, RIDI_DEVICENAME, pn, ref len);
            string path = Marshal.PtrToStringUni(pn);
            Marshal.FreeHGlobal(pn);

            uint psz = 0;
            GetRawInputDeviceInfo(list[d].hDevice, RIDI_PREPARSEDDATA, IntPtr.Zero, ref psz);
            IntPtr pp = Marshal.AllocHGlobal((int)psz);
            GetRawInputDeviceInfo(list[d].hDevice, RIDI_PREPARSEDDATA, pp, ref psz);
            HIDP_CAPS caps; HidP_GetCaps(pp, out caps);

            found++;
            Console.WriteLine("==================================================================");
            Console.WriteLine("Device {0}: VID_{1} PID_{2:X4}  usage {3:X}/{4:X}  input report {5} bytes", found, vid, info.dwProductId, info.usUsagePage, info.usUsage, caps.InputReportByteLength);
            Console.WriteLine(path);
            Console.WriteLine("Descriptor: {0} value caps (axes/hats), {1} button caps", caps.NumberInputValueCaps, caps.NumberInputButtonCaps);

            List<Ctl> ctls = new List<Ctl>();
            ushort vl = caps.NumberInputValueCaps; HIDP_CAPS_ELEM[] vc = new HIDP_CAPS_ELEM[Math.Max(vl, (ushort)1)];
            if (vl > 0) HidP_GetValueCaps(0, vc, ref vl, pp);
            int axes = 0, hats = 0;
            for (int i = 0; i < vl; i++)
            {
                int lo = vc[i].UsageMin, hi = vc[i].IsRange != 0 ? vc[i].UsageMax : vc[i].UsageMin;
                for (int u = lo; u <= hi; u++)
                {
                    Ctl c = new Ctl(); c.Kind = (vc[i].UsagePage == 1 && u == 0x39) ? "hat" : "axis"; c.Page = vc[i].UsagePage; c.Usage = (ushort)u;
                    c.Lo = vc[i].LogicalMin_Value; c.Hi = vc[i].LogicalMax_Value; c.Bits = vc[i].BitSize_Value;
                    ctls.Add(c); if (c.Kind == "hat") hats++; else axes++;
                }
            }
            ushort bl = caps.NumberInputButtonCaps; HIDP_CAPS_ELEM[] bc = new HIDP_CAPS_ELEM[Math.Max(bl, (ushort)1)];
            if (bl > 0) HidP_GetButtonCaps(0, bc, ref bl, pp);
            int buttons = 0;
            for (int i = 0; i < bl; i++)
            {
                int lo = bc[i].UsageMin, hi = bc[i].IsRange != 0 ? bc[i].UsageMax : bc[i].UsageMin;
                for (int u = lo; u <= hi; u++) { Ctl c = new Ctl(); c.Kind = "button"; c.Page = bc[i].UsagePage; c.Usage = (ushort)u; ctls.Add(c); buttons++; }
            }
            Console.WriteLine("=> {0} axes, {1} hats, {2} buttons declared by the radio", axes, hats, buttons);
            foreach (Ctl c in ctls)
                if (c.Kind != "button") Console.WriteLine("   {0,-5} {1,-8} bits {2,2}  logical {3}..{4}", c.Kind, Name(c.Page, c.Usage), c.Bits, c.Lo, c.Hi);

            IntPtr h = CreateFile(path, 0x80000000, 3, IntPtr.Zero, 3, 0x40000000, IntPtr.Zero);
            if (h == new IntPtr(-1)) { Console.WriteLine("(could not open the device for reading: error {0})", Marshal.GetLastWin32Error()); Marshal.FreeHGlobal(pp); continue; }
            byte[] rep = new byte[caps.InputReportByteLength];
            Console.WriteLine("Watching live for {0} s: flip every switch, move sticks and pots now...", seconds);
            int ok = 0;
            IntPtr ev = CreateEvent(IntPtr.Zero, true, false, null);
            IntPtr ub = Marshal.AllocHGlobal(rep.Length);
            bool streamed = !HidD_GetInputReport(h, rep, (uint)rep.Length);
            Console.WriteLine("(read mode: {0})", streamed ? "streamed input reports" : "GET_REPORT polling");
            DateTime end = DateTime.Now.AddSeconds(seconds);
            while (DateTime.Now < end)
            {
                Array.Clear(rep, 0, rep.Length);
                bool got = streamed ? ReadStreamed(h, ev, ub, rep, 100) : HidD_GetInputReport(h, rep, (uint)rep.Length);
                if (got)
                {
                    ok++;
                    ushort[] pressed = new ushort[256]; uint pl = 256;
                    bool havePressed = HidP_GetUsages(0, 9, 0, pressed, ref pl, pp, rep, (uint)rep.Length) == 0x110000;
                    foreach (Ctl c in ctls)
                    {
                        uint v = 0;
                        if (c.Kind == "button")
                        {
                            bool down = false;
                            if (havePressed) for (int k = 0; k < pl; k++) if (pressed[k] == c.Usage) down = true;
                            v = down ? 1u : 0u;
                        }
                        else if (HidP_GetUsageValue(0, c.Page, 0, c.Usage, out v, pp, rep, (uint)rep.Length) != 0x110000) continue;
                        if (v < c.Min) c.Min = v; if (v > c.Max) c.Max = v;
                        if (c.Max != c.Min) c.Moved = true;
                    }
                }
                if (!streamed) Thread.Sleep(20);
            }
            Marshal.FreeHGlobal(ub);
            CloseHandle(h);
            if (ok == 0) Console.WriteLine("(HidD_GetInputReport returned no data; the device may need a different read path)");
            Console.WriteLine("---- what MOVED during the {0} s ----", seconds);
            int movedAxes = 0, movedButtons = 0; string movedList = "";
            int bi = 0;
            foreach (Ctl c in ctls)
            {
                if (c.Kind == "button") { bi++; if (c.Moved) { movedButtons++; movedList += string.Format("  button {0} toggled\n", c.Usage); } continue; }
                if (c.Moved) { movedAxes++; movedList += string.Format("  {0,-5} {1,-8} {2}..{3}\n", c.Kind, Name(c.Page, c.Usage), c.Min, c.Max); }
            }
            Console.Write(movedList.Length > 0 ? movedList : "  nothing moved\n");
            Console.WriteLine("=> {0} of {1} axes moved, {2} of {3} buttons toggled", movedAxes, axes + hats, movedButtons, buttons);
            if (axes + hats > movedAxes + 0 && movedAxes < axes) Console.WriteLine("   Axes that never moved are not driven by anything on the radio: add a Mixer line (SA..SH -> CH5..CH8, more -> CH9+ become buttons).");
            Marshal.FreeHGlobal(pp);
        }
        if (found == 0) Console.WriteLine("No USB HID joystick / gamepad found. Plug the Taranis in with USB mode 'Joystick (HID)' (not 'Storage' or 'Serial').");
    }
}
'@

Add-Type -TypeDefinition $src -Language CSharp
[HidProbe]::Run($Seconds, $Vid)
