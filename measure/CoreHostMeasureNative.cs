using System;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Threading;
using System.Drawing;
using System.Drawing.Imaging;

public static class CoreHostMeasureNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int left, top, right, bottom; }

    [StructLayout(LayoutKind.Sequential)]
    public struct POINT { public int x, y; }

    [StructLayout(LayoutKind.Sequential)]
    public struct FILETIME { public uint low, high; }

    [StructLayout(LayoutKind.Sequential)]
    struct MOUSEINPUT
    {
        public int dx;
        public int dy;
        public uint mouseData;
        public uint dwFlags;
        public uint time;
        public UIntPtr dwExtraInfo;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct INPUT
    {
        public uint type;
        public MOUSEINPUT mi;
    }

    [DllImport("user32.dll", SetLastError = true)]
    static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll", SetLastError = true)]
    static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);

    [DllImport("shcore.dll", SetLastError = true)]
    static extern int SetProcessDpiAwareness(int value);

    [DllImport("user32.dll")]
    public static extern uint GetDpiForWindow(IntPtr hwnd);

    [DllImport("user32.dll")]
    public static extern bool GetClientRect(IntPtr hwnd, out RECT rect);

    [DllImport("user32.dll")]
    public static extern bool ClientToScreen(IntPtr hwnd, ref POINT point);

    [DllImport("user32.dll")]
    static extern bool SetForegroundWindow(IntPtr hwnd);

    [DllImport("user32.dll")]
    static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    static extern IntPtr ShowWindow(IntPtr hwnd, int command);

    [DllImport("user32.dll")]
    static extern bool IsIconic(IntPtr hwnd);

    [DllImport("user32.dll")]
    static extern bool BringWindowToTop(IntPtr hwnd);

    [DllImport("user32.dll")]
    static extern bool AttachThreadInput(uint attach, uint attachTo, bool value);

    [DllImport("user32.dll")]
    static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint processId);

    [DllImport("kernel32.dll")]
    static extern uint GetCurrentThreadId();

    [DllImport("user32.dll")]
    static extern int GetSystemMetrics(int index);

    [DllImport("user32.dll", SetLastError = true)]
    static extern uint SendInput(uint count, INPUT[] input, int size);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr OpenThread(uint access, bool inherit, uint threadId);

    [DllImport("kernel32.dll")]
    static extern bool CloseHandle(IntPtr handle);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool GetThreadTimes(IntPtr thread, out FILETIME creation, out FILETIME exit,
                                      out FILETIME kernel, out FILETIME user);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    static extern int GetThreadDescription(IntPtr thread, out IntPtr description);

    [DllImport("kernel32.dll")]
    static extern IntPtr LocalFree(IntPtr memory);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern IntPtr OpenProcess(uint access, bool inherit, int processId);

    [DllImport("kernel32.dll")]
    static extern bool QueryProcessCycleTime(IntPtr process, out ulong cycles);

    [DllImport("kernel32.dll")]
    static extern bool GetProcessTimes(IntPtr process, out FILETIME creation, out FILETIME exit,
                                       out FILETIME kernel, out FILETIME user);

    [DllImport("winmm.dll")]
    static extern uint timeBeginPeriod(uint period);

    [DllImport("winmm.dll")]
    static extern uint timeEndPeriod(uint period);

    static readonly INPUT[] InputBuffer = new INPUT[1];
    static int virtualLeft;
    static int virtualTop;
    static int virtualWidth;
    static int virtualHeight;

    public static int LastMouseMoves { get; private set; }
    public static long LastMoveDurationMs { get; private set; }

    static long ToMilliseconds(FILETIME value)
    {
        return (((long)value.high << 32) | value.low) / 10000;
    }

    public static string EnableDpiAwareness()
    {
        bool processV2 = false;
        bool processV1 = false;
        IntPtr previous = IntPtr.Zero;
        try { processV2 = SetProcessDpiAwarenessContext(new IntPtr(-4)); } catch { }
        try { processV1 = SetProcessDpiAwareness(2) == 0; } catch { }
        try { previous = SetThreadDpiAwarenessContext(new IntPtr(-4)); } catch { }
        return "process_v2=" + (processV2 ? 1 : 0) +
               ";process_v1=" + (processV1 ? 1 : 0) +
               ";thread_v2=" + (previous != IntPtr.Zero ? 1 : 0);
    }

    public static bool ForceForeground(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero) return false;
        ShowWindow(hwnd, 9);
        if (IsIconic(hwnd)) ShowWindow(hwnd, 9);
        bool result = SetForegroundWindow(hwnd);
        if (!result)
        {
            uint dummy;
            uint foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), out dummy);
            uint targetThread = GetWindowThreadProcessId(hwnd, out dummy);
            uint currentThread = GetCurrentThreadId();
            if (foregroundThread != 0) AttachThreadInput(currentThread, foregroundThread, true);
            if (targetThread != 0) AttachThreadInput(currentThread, targetThread, true);
            BringWindowToTop(hwnd);
            ShowWindow(hwnd, 5);
            SetForegroundWindow(hwnd);
            if (foregroundThread != 0) AttachThreadInput(currentThread, foregroundThread, false);
            if (targetThread != 0) AttachThreadInput(currentThread, targetThread, false);
        }
        Thread.Sleep(100);
        return GetForegroundWindow() == hwnd;
    }

    public static bool HasForeground(IntPtr hwnd)
    {
        return GetForegroundWindow() == hwnd;
    }

    public static void WaitUntil(Stopwatch watch, double milliseconds)
    {
        while (watch.Elapsed.TotalMilliseconds < milliseconds && watch.IsRunning)
        {
            Thread.SpinWait(200);
        }
    }

    static void UpdateVirtualScreen()
    {
        virtualLeft = GetSystemMetrics(76);
        virtualTop = GetSystemMetrics(77);
        virtualWidth = Math.Max(1, GetSystemMetrics(78));
        virtualHeight = Math.Max(1, GetSystemMetrics(79));
    }

    static void SendMouse(uint flags, int dx, int dy)
    {
        InputBuffer[0].type = 0;
        InputBuffer[0].mi.dx = dx;
        InputBuffer[0].mi.dy = dy;
        InputBuffer[0].mi.mouseData = 0;
        InputBuffer[0].mi.dwFlags = flags;
        InputBuffer[0].mi.time = 0;
        InputBuffer[0].mi.dwExtraInfo = UIntPtr.Zero;
        SendInput(1, InputBuffer, Marshal.SizeOf(typeof(INPUT)));
    }

    public static void MoveMouseAbsolute(double x, double y)
    {
        if (virtualWidth <= 0 || virtualHeight <= 0) UpdateVirtualScreen();
        int nx = (int)Math.Round((x - virtualLeft) * 65535.0 / Math.Max(1, virtualWidth - 1));
        int ny = (int)Math.Round((y - virtualTop) * 65535.0 / Math.Max(1, virtualHeight - 1));
        SendMouse(0x0001 | 0x8000 | 0x4000, nx, ny);
    }

    static void ButtonDown() { SendMouse(0x0002, 0, 0); }
    static void ButtonUp() { SendMouse(0x0004, 0, 0); }

    static void SaveScreenshot(string path, int left, int top, int width, int height)
    {
        if (string.IsNullOrEmpty(path)) return;
        using (Bitmap bitmap = new Bitmap(width, height))
        using (Graphics graphics = Graphics.FromImage(bitmap))
        {
            graphics.CopyFromScreen(left, top, 0, 0, new Size(width, height));
            bitmap.Save(path, ImageFormat.Png);
        }
    }

    public static void Capture(string path, int left, int top, int width, int height)
    {
        SaveScreenshot(path, left, top, width, height);
    }

    public static long Drag(int xCenter, int xAmplitude, int yBottom, int yTop, int cycles, double intervalMs,
                            double speedPxPerSecond, double xFrequencyHz)
    {
        return DragCore(xCenter, xAmplitude, yBottom, yTop, cycles, intervalMs, speedPxPerSecond, xFrequencyHz,
                        null, null, null, 0, 0, 0, 0, 0);
    }

    public static long DragWithShots(int xCenter, int xAmplitude, int yBottom, int yTop, int cycles, double intervalMs,
                                     double speedPxPerSecond, double xFrequencyHz, int duringAfterSamples,
                                     string duringPath, string topPath, string afterPath,
                                     int left, int top, int width, int height)
    {
        return DragCore(xCenter, xAmplitude, yBottom, yTop, cycles, intervalMs, speedPxPerSecond, xFrequencyHz,
                        duringPath, topPath, afterPath, duringAfterSamples, left, top, width, height);
    }

    static double XPosition(int xCenter, int xAmplitude, double frequencyHz, double seconds)
    {
        return xCenter + xAmplitude * Math.Sin(2.0 * Math.PI * frequencyHz * seconds);
    }

    static long DragCore(int xCenter, int xAmplitude, int yBottom, int yTop, int cycles, double intervalMs,
                         double speedPxPerSecond, double xFrequencyHz,
                         string duringPath, string topPath, string afterPath, int duringAfterSamples,
                         int left, int top, int width, int height)
    {
        if (cycles < 1) cycles = 1;
        if (intervalMs <= 0.0) intervalMs = 1.0;
        if (speedPxPerSecond <= 0.0) speedPxPerSecond = 1.0;
        if (xFrequencyHz <= 0.0) xFrequencyHz = 0.0;
        if (yBottom < yTop)
        {
            int swap = yBottom;
            yBottom = yTop;
            yTop = swap;
        }
        UpdateVirtualScreen();
        timeBeginPeriod(1);
        try
        {
            Stopwatch watch = Stopwatch.StartNew();
            double next = 0.0;
            int totalMoves = 0;
            long moveStartMs = 0;
            long moveDurationMs = 0;
            MoveMouseAbsolute(xCenter, yBottom);
            Thread.Sleep(60);

            for (int cycle = 0; cycle < cycles; ++cycle)
            {
                ButtonDown();
                WaitUntil(watch, next);
                next += intervalMs;
                double legStart = watch.Elapsed.TotalSeconds;
                moveStartMs = watch.ElapsedMilliseconds;
                int sample = 0;
                while (true)
                {
                    WaitUntil(watch, next);
                    next += intervalMs;
                    double elapsedSeconds = watch.Elapsed.TotalSeconds;
                    double t = elapsedSeconds - legStart;
                    double y = yBottom - speedPxPerSecond * t;
                    if (y <= yTop)
                    {
                        y = yTop;
                    }
                    MoveMouseAbsolute(XPosition(xCenter, xAmplitude, xFrequencyHz, elapsedSeconds), y);
                    ++totalMoves;
                    ++sample;
                    if (cycle == 0 && duringAfterSamples > 0 && sample == duringAfterSamples &&
                        !string.IsNullOrEmpty(duringPath))
                    {
                        SaveScreenshot(duringPath, left, top, width, height);
                        next = watch.Elapsed.TotalMilliseconds + intervalMs;
                    }
                    if (y <= yTop + 0.0001)
                    {
                        break;
                    }
                }
                moveDurationMs += watch.ElapsedMilliseconds - moveStartMs;
                if (cycle == 0 && !string.IsNullOrEmpty(topPath))
                {
                    SaveScreenshot(topPath, left, top, width, height);
                    next = watch.Elapsed.TotalMilliseconds + intervalMs;
                }
                ButtonUp();
                next += 100.0;
                WaitUntil(watch, next);

                MoveMouseAbsolute(XPosition(xCenter, xAmplitude, xFrequencyHz, watch.Elapsed.TotalSeconds), yTop);
                Thread.Sleep(20);
                ButtonDown();
                WaitUntil(watch, next);
                next += intervalMs;
                legStart = watch.Elapsed.TotalSeconds;
                moveStartMs = watch.ElapsedMilliseconds;
                while (true)
                {
                    WaitUntil(watch, next);
                    next += intervalMs;
                    double elapsedSeconds = watch.Elapsed.TotalSeconds;
                    double t = elapsedSeconds - legStart;
                    double y = yTop + speedPxPerSecond * t;
                    if (y >= yBottom)
                    {
                        y = yBottom;
                    }
                    MoveMouseAbsolute(XPosition(xCenter, xAmplitude, xFrequencyHz, elapsedSeconds), y);
                    ++totalMoves;
                    if (y >= yBottom - 0.0001)
                    {
                        break;
                    }
                }
                moveDurationMs += watch.ElapsedMilliseconds - moveStartMs;
                ButtonUp();
                next += 100.0;
                WaitUntil(watch, next);
            }
            LastMouseMoves = totalMoves;
            LastMoveDurationMs = moveDurationMs;
            if (!string.IsNullOrEmpty(afterPath))
            {
                SaveScreenshot(afterPath, left, top, width, height);
            }
            return watch.ElapsedMilliseconds;
        }
        finally
        {
            ButtonUp();
            timeEndPeriod(1);
        }
    }

    public static ulong ProcessCycles(int processId)
    {
        IntPtr handle = OpenProcess(0x1000, false, processId);
        if (handle == IntPtr.Zero) return 0;
        try
        {
            ulong cycles;
            return QueryProcessCycleTime(handle, out cycles) ? cycles : 0;
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    public static long ProcessCpuMs(int processId)
    {
        IntPtr handle = OpenProcess(0x0400, false, processId);
        if (handle == IntPtr.Zero) handle = OpenProcess(0x1000, false, processId);
        if (handle == IntPtr.Zero) return 0;
        try
        {
            FILETIME creation, exit, kernel, user;
            if (!GetProcessTimes(handle, out creation, out exit, out kernel, out user)) return 0;
            return ToMilliseconds(kernel) + ToMilliseconds(user);
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    public static long ThreadCpuMs(uint threadId)
    {
        IntPtr handle = OpenThread(0x0040, false, threadId);
        if (handle == IntPtr.Zero) return -1;
        try
        {
            FILETIME creation, exit, kernel, user;
            if (!GetThreadTimes(handle, out creation, out exit, out kernel, out user)) return -2;
            return ToMilliseconds(kernel) + ToMilliseconds(user);
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    public static string ThreadName(uint threadId)
    {
        IntPtr handle = OpenThread(0x0800, false, threadId);
        if (handle == IntPtr.Zero) return "";
        try
        {
            IntPtr description;
            int result = GetThreadDescription(handle, out description);
            if (result < 0 || description == IntPtr.Zero) return "";
            try { return Marshal.PtrToStringUni(description) ?? ""; }
            finally { LocalFree(description); }
        }
        finally
        {
            CloseHandle(handle);
        }
    }
}
