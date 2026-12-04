param([string]$Executable='build\chat.exe')
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ImageUi {
 [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left,Top,Right,Bottom; }
 [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr value);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window,out Rect rect);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window,IntPtr after,int x,int y,int width,int height,uint flags);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr window,IntPtr dc,uint flags);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window,uint message,IntPtr wParam,IntPtr lParam);
}
'@
$null=[ImageUi]::SetThreadDpiAwarenessContext([IntPtr](-4))
$root=Split-Path $PSScriptRoot -Parent
if(![IO.Path]::IsPathRooted($Executable)){$Executable=Join-Path $root $Executable}
$fixture=Join-Path $root ('build\image-ui-'+[Guid]::NewGuid().ToString('N'))
$workspace=Join-Path $fixture '.workspace\ImG01'
$null=New-Item -ItemType Directory -Path $workspace -Force
Copy-Item -LiteralPath $Executable -Destination (Join-Path $fixture 'chat.exe')
Set-Content -LiteralPath (Join-Path $fixture '.env') -Value ''
$image=New-Object Drawing.Bitmap(1600,800)
$graphics=[Drawing.Graphics]::FromImage($image)
$graphics.Clear([Drawing.Color]::FromArgb(20,180,120))
$image.Save((Join-Path $workspace 'preview.png'),[Drawing.Imaging.ImageFormat]::Png)
$graphics.Dispose();$image.Dispose()
$message=@{role='assistant';text='![Workspace preview](preview.png)';activity='';tool_call_id='';tool_calls=@();attachments=@()}
$history=@{version=1;active_chat_id='ImG01';chats=@(@{id='ImG01';title='Image preview';draft='';messages=@($message);context=@()})}
$history|ConvertTo-Json -Depth 10|Set-Content -LiteralPath (Join-Path $fixture 'chat-history.json') -Encoding UTF8
@{version=1;left=100;top=100;right=1500;bottom=1100;maximized=$false}|ConvertTo-Json -Depth 4|Set-Content -LiteralPath (Join-Path $fixture 'window-state.json') -Encoding UTF8
function Capture([IntPtr]$window,[string]$name) {
 $rect=New-Object ImageUi+Rect;$null=[ImageUi]::GetClientRect($window,[ref]$rect)
 $bitmap=New-Object Drawing.Bitmap($rect.Right,$rect.Bottom);$drawing=[Drawing.Graphics]::FromImage($bitmap)
 $dc=$drawing.GetHdc()
 try{$null=[ImageUi]::PrintWindow($window,$dc,3)}finally{$drawing.ReleaseHdc($dc);$drawing.Dispose()}
 $bitmap.Save((Join-Path $root "build\$name"),[Drawing.Imaging.ImageFormat]::Png)
 $left=$bitmap.Width;$right=-1;$top=$bitmap.Height;$bottom=-1
 for($y=0;$y -lt $bitmap.Height;$y+=2){for($x=0;$x -lt $bitmap.Width;$x+=2){
  $pixel=$bitmap.GetPixel($x,$y)
  if([Math]::Abs($pixel.R-20) -le 2 -and [Math]::Abs($pixel.G-180) -le 2 -and [Math]::Abs($pixel.B-120) -le 2){$left=[Math]::Min($left,$x);$right=[Math]::Max($right,$x);$top=[Math]::Min($top,$y);$bottom=[Math]::Max($bottom,$y)}
 }}
 $bitmap.Dispose()
 return @{width=$right-$left+2;height=$bottom-$top+2}
}
$process=$null
try {
 $process=Start-Process -FilePath (Join-Path $fixture 'chat.exe') -WindowStyle Hidden -PassThru
 $null=$process.WaitForInputIdle(5000);$process.Refresh();$window=$process.MainWindowHandle
 if($window -eq [IntPtr]::Zero){throw 'Image fixture window not created'}
 # Restore the window, then size it using physical pixels for reproducible captures.
 $null=[ImageUi]::PostMessage($window,0x112,[IntPtr]0xF120,[IntPtr]::Zero)
 Start-Sleep -Milliseconds 200
 $null=[ImageUi]::SetWindowPos($window,[IntPtr]::Zero,100,100,1400,1000,0x14)
 Start-Sleep -Milliseconds 1200
 $wide=Capture $window 'chat-images-wide.png'
 if($wide.width -lt 300 -or [Math]::Abs($wide.width-2*$wide.height) -gt 6){throw 'Wide image missing or aspect ratio incorrect'}
 $null=[ImageUi]::SetWindowPos($window,[IntPtr]::Zero,100,100,800,1000,0x14)
 Start-Sleep -Milliseconds 300
 $narrow=Capture $window 'chat-images-narrow.png'
 if($narrow.width -ge $wide.width -or $narrow.width -lt 100 -or [Math]::Abs($narrow.width-2*$narrow.height) -gt 6){throw 'Image did not resize proportionally with chat column'}
 $null=[ImageUi]::PostMessage($window,0x10,[IntPtr]::Zero,[IntPtr]::Zero)
 if(!$process.WaitForExit(5000)){throw 'Fixture did not close'}
 $process=Start-Process -FilePath (Join-Path $fixture 'chat.exe') -WindowStyle Hidden -PassThru
 $null=$process.WaitForInputIdle(5000);$process.Refresh();$window=$process.MainWindowHandle
 Start-Sleep -Milliseconds 1200
 $restored=Capture $window 'chat-images-restored.png'
 if($restored.width -lt 100){throw 'Workspace image did not render after history restore'}
 Write-Output "PASS: Workspace image renders, fits on resize ($($wide.width) -> $($narrow.width) px), and reloads from saved history."
} finally {
 if($process -and !$process.HasExited){$null=[ImageUi]::PostMessage($process.MainWindowHandle,0x10,[IntPtr]::Zero,[IntPtr]::Zero);if(!$process.WaitForExit(5000)){$process.Kill()}}
}
