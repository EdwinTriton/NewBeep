Add-Type -AssemblyName System.Drawing
$dir=New-Item -ItemType Directory -Force build/strike
foreach($file in Get-ChildItem assets/emoji/*.png){
 $b=New-Object System.Drawing.Bitmap 32,32
 $g=[System.Drawing.Graphics]::FromImage($b)
 $im=[System.Drawing.Image]::FromFile($file.FullName)
 try{
  $g.InterpolationMode=[System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $g.DrawImage($im,0,0,32,32)
  $b.Save((Join-Path $dir.FullName $file.Name),[System.Drawing.Imaging.ImageFormat]::Png)
 }finally{$im.Dispose();$g.Dispose();$b.Dispose()}
}
