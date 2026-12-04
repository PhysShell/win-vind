param(
    [Parameter(Mandatory)][string]$PortablePath,
    [Parameter(Mandatory)][string]$ForegroundTitle,
    [Parameter(Mandatory)][string]$ResultsPath,
    [ValidateRange(1, 30)][int]$Samples = 10
)

$ErrorActionPreference = 'Stop'
if ($env:USERNAME -ne 'WDAGUtilityAccount') {
    throw 'Run this benchmark inside an isolated Windows Sandbox session.'
}
if (Get-Process win-vind -ErrorAction SilentlyContinue) {
    throw 'Close the other guest win-vind instance before starting the benchmark.'
}

Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type -ReferencedAssemblies System.Drawing, System.Windows.Forms -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;

public sealed class HintFrame : IDisposable {
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern int GetWindowText(IntPtr hwnd, StringBuilder text, int count);

    readonly Rectangle region = Screen.PrimaryScreen.Bounds;
    readonly Bitmap frame;
    readonly Graphics graphics;
    readonly int[] pixels;

    public HintFrame() {
        frame = new Bitmap(region.Width, region.Height, PixelFormat.Format32bppRgb);
        graphics = Graphics.FromImage(frame);
        pixels = new int[region.Width * region.Height];
    }

    public string ForegroundTitle() {
        var title = new StringBuilder(512);
        GetWindowText(GetForegroundWindow(), title, title.Capacity);
        return title.ToString();
    }

    public int Count(int color) {
        graphics.CopyFromScreen(region.Location, Point.Empty, region.Size);
        var area = new Rectangle(Point.Empty, region.Size);
        var data = frame.LockBits(area, ImageLockMode.ReadOnly, PixelFormat.Format32bppRgb);
        try {
            if (data.Stride != region.Width * 4) throw new InvalidOperationException("Unexpected screen image stride");
            Marshal.Copy(data.Scan0, pixels, 0, pixels.Length);
        } finally {
            frame.UnlockBits(data);
        }

        var remaining = new HashSet<int>();
        for (var i = 0; i < pixels.Length; ++i) {
            if ((pixels[i] & 0xffffff) == color) remaining.Add(i);
        }

        var count = 0;
        var component = new Queue<int>();
        while (remaining.Count > 0) {
            var first = remaining.GetEnumerator();
            first.MoveNext();
            var root = first.Current;
            first.Dispose();
            remaining.Remove(root);
            component.Enqueue(root);
            var size = 0;
            while (component.Count > 0) {
                var index = component.Dequeue();
                ++size;
                if (index % region.Width > 0 && remaining.Remove(index - 1)) component.Enqueue(index - 1);
                if (index % region.Width < region.Width - 1 && remaining.Remove(index + 1)) component.Enqueue(index + 1);
                if (remaining.Remove(index - region.Width)) component.Enqueue(index - region.Width);
                if (remaining.Remove(index + region.Width)) component.Enqueue(index + region.Width);
            }
            if (size >= 30) ++count;
        }
        return count;
    }

    public void Dispose() {
        graphics.Dispose();
        frame.Dispose();
    }
}
'@

$benchmarkDir = Join-Path $env:TEMP ('win-vind-hint-benchmark-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $benchmarkDir,(Join-Path $benchmarkDir 'config') | Out-Null
$source = Get-Item -LiteralPath $PortablePath
Copy-Item -LiteralPath (Join-Path $source.FullName 'win-vind.exe'),(Join-Path $source.FullName 'resources') -Destination $benchmarkDir -Recurse
Set-Content -LiteralPath (Join-Path $benchmarkDir 'resources/.instype') -Encoding Ascii -Value 'portable'
$config = Join-Path $benchmarkDir 'config/.vindrc'
$program = Join-Path $benchmarkDir 'win-vind.exe'
$frame = [HintFrame]::new()

try {
    foreach ($cache in @('nouiacachebuild', 'uiacachebuild')) {
        foreach ($command in @('easyclick', 'easyclick_all')) {
            for ($sample = 1; $sample -le $Samples; $sample++) {
                if ($frame.ForegroundTitle() -ne $ForegroundTitle) {
                    throw 'Foreground window changed before the sample.'
                }
                $color = Get-Random -Minimum 0xe00000 -Maximum 0xff30ff
                $background = '{0:x6}' -f $color
                $lines = @('version mouseless', 'set listen_interval=0.05', 'set novcmdline',
                    "set $cache", "set easyclick_bgcolor=$background")
                Set-Content -LiteralPath $config -Encoding Ascii -Value $lines
                $instance = Start-Process -FilePath $program -WorkingDirectory $benchmarkDir -WindowStyle Hidden -PassThru
                try {
                    Start-Sleep -Milliseconds 350
                    $mode = Start-Process -FilePath $program -WorkingDirectory $benchmarkDir -WindowStyle Hidden -PassThru -ArgumentList '--func to_gui_normal'
                    if (!$mode.WaitForExit(3000) -or $mode.ExitCode -ne 0) {
                        throw 'win-vind did not acknowledge the mode command.'
                    }
                    Start-Sleep -Milliseconds 850
                    if ($frame.Count($color) -ne 0 -or $frame.ForegroundTitle() -ne $ForegroundTitle) {
                        throw 'The measurement color is already present or focus changed.'
                    }
                    $clock = [Diagnostics.Stopwatch]::StartNew()
                    $request = Start-Process -FilePath $program -WorkingDirectory $benchmarkDir -WindowStyle Hidden -PassThru -ArgumentList "--func $command"
                    $rendered = 0
                    do {
                        $rendered = $frame.Count($color)
                        if ($rendered -eq 0) { Start-Sleep -Milliseconds 10 }
                    } while ($rendered -eq 0 -and $clock.ElapsedMilliseconds -lt 3000)
                    $observed = if ($rendered -gt 0) { $clock.Elapsed.TotalMilliseconds }
                    Start-Sleep -Milliseconds 100
                    $labels = $frame.Count($color)
                    if (!$request.WaitForExit(2000) -or $request.ExitCode -ne 0) {
                        throw 'win-vind did not acknowledge the picker command.'
                    }
                    [pscustomobject]@{
                        app = $ForegroundTitle
                        command = $command
                        cache = $cache
                        sample = $sample
                        firstFrameMs = $observed
                        visibleLabels = $labels
                        foregroundStable = $frame.ForegroundTitle() -eq $ForegroundTitle
                    } | Export-Csv -LiteralPath $ResultsPath -NoTypeInformation -Append -Encoding UTF8
                }
                finally {
                    if (!$instance.HasExited) { $instance.Kill() }
                    $instance.WaitForExit()
                    $instance.Dispose()
                }
            }
        }
    }
}
finally {
    $frame.Dispose()
}
