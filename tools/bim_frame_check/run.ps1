# Runs before.exe and after.exe twice each (a first start and a later one) and prints what they saw,
# with a small picture of the screen as text.
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
$env:LAPIN_EXE = "$PWD\lapin\Lapin\Lapin.exe"
foreach ($v in 'before', 'after') {
  Remove-Item -Recurse -Force "$env:APPDATA\ro.ciuntucbimstudio.lapin" -ErrorAction SilentlyContinue
  foreach ($pass in 1, 2) {
    $p = Start-Process ".\$v.exe" -PassThru -RedirectStandardOutput "$v$pass.txt" -NoNewWindow
    Start-Sleep 45
    $size = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $full = New-Object System.Drawing.Bitmap 1020, 730
    [System.Drawing.Graphics]::FromImage($full).CopyFromScreen(0, 0, 0, 0, $full.Size)
    $small = New-Object System.Drawing.Bitmap $full, 765, 548
    $codec = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object MimeType -eq 'image/jpeg'
    $opts = New-Object System.Drawing.Imaging.EncoderParameters 1
    $opts.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter ([System.Drawing.Imaging.Encoder]::Quality), 55L
    $ms = New-Object System.IO.MemoryStream
    $small.Save($ms, $codec, $opts)
    $p.WaitForExit(40000) | Out-Null
    Get-Process Lapin, lapin-host -ErrorAction SilentlyContinue | Stop-Process -Force
    Write-Output "== $v, start $pass (screen $($size.Width)x$($size.Height))"
    Get-Content "$v$pass.txt"
    Write-Output "PICTURE-$v-$pass $([Convert]::ToBase64String($ms.ToArray()))"
    Start-Sleep 3
  }
}
