param([string]$Source, [string]$OutputPath, [int]$Dpi = 150)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$lines = Get-Content -LiteralPath $Source -Encoding UTF8
$boxes = @{}
$layout = @{}
foreach ($line in $lines) {
    if ($line -match "^' (canvas|box|link|entry|boundary) (.+)$") {
        $values = $Matches[2].Split(' ')
        switch ($Matches[1]) {
            canvas { $width, $height = [int[]]$values }
            box { $boxes[$values[0]] = [int[]]$values[1..3] }
            link { $layout[$values[0]] = $values[1..2] }
            boundary { $boundary = [int]$values[0] }
            entry { $entry = [int]$values[0] }
        }
    }
}
$scale = $Dpi / 80.0
$bitmap = [Drawing.Bitmap]::new([int]($width*$scale), [int]($height*$scale))
$g = [Drawing.Graphics]::FromImage($bitmap)
$pen = [Drawing.Pen]::new([Drawing.Color]::Black, 1.3)
$dash = $pen.Clone()
$dash.DashPattern = [single[]]@(5, 3)
$format = [Drawing.StringFormat]::new()
$format.Alignment = $format.LineAlignment = 'Center'
function Write-Label([string]$value, $x, $y, $size=16, $style='Regular') {
    $font = [Drawing.Font]::new('Microsoft YaHei', [single]$size, [Drawing.FontStyle]$style, [Drawing.GraphicsUnit]::Pixel)
    try {
        $g.DrawString($value,$font,[Drawing.Brushes]::Black,[Drawing.PointF]::new($x,$y),$format)
    } finally { $font.Dispose() }
}
function Draw-Segment($x,$y,$u,$v,$stroke=$pen) {
    $g.DrawLine($stroke,[single]$x,[single]$y,[single]$u,[single]$v)
}
function Draw-Port($x,$y) {
    $g.FillRectangle([Drawing.Brushes]::White,($x-5),($y-5),10,10)
    $g.DrawRectangle($pen,($x-5),($y-5),10,10)
}
function Draw-Component($x,$y,$w,$h,$name,$description) {
    $g.DrawRectangle($pen,$x,$y,$w,$h)
    $g.DrawRectangle($pen,($x+$w-26),($y+9),16,20)
    foreach ($dy in 13,21) {
        $g.FillRectangle([Drawing.Brushes]::White,($x+$w-30),($y+$dy),9,4)
        $g.DrawRectangle($pen,($x+$w-30),($y+$dy),9,4)
    }
    Write-Label '«component»' ($x+$w/2) ($y+16) 14
    Write-Label $name ($x+$w/2) ($y+40) 18 Bold
    if ($description) { Write-Label $description ($x+$w/2) ($y+65) 16 }
}
# Draw in local coordinates: the client faces right. The two interface
# symbols have separate stems. Only the intervening dependency is dashed.
function Draw-Usage($from,$to,$axis,$pos,$label) {
    $x,$y,$w=$boxes[$from]
    $u,$v,$z=$boxes[$to]
    if ($axis -eq 'input') {
        # Delegate the boundary port to the adapter port.
        Draw-Port $pos $v
        Draw-Segment $pos ($entry+5) $pos ($v-5)
        $v = $entry
        $axis = 'v'
    } elseif ($axis -eq 'external') {
        # Delegate the required interface to the enclosing component port.
        $inner = $y + 84
        if ($boundary -le $inner -or $boundary -ge $v) { throw "Invalid boundary: $from -> $to" }
        Draw-Port $pos $inner
        Draw-Segment $pos ($inner+5) $pos ($boundary-5)
        $y = $boundary - 84
        $axis = 'v'
    }
    $state=$g.Save()
    if ($axis -like 'v*') {
        $length=$v-$y-84
        $g.TranslateTransform($pos,($y+84))
        $g.RotateTransform(90)
    } elseif ($axis -eq 'up') {
        $length=$y-$v-84
        $g.TranslateTransform($pos,$y)
        $g.RotateTransform(-90)
    } elseif ($axis -eq 'r') {
        $length=$u-$x-$w
        $g.TranslateTransform(($x+$w),$pos)
    } else {
        $length=$x-$u-$z
        $g.TranslateTransform($x,$pos)
        $g.RotateTransform(180)
    }
    if ($length -lt 96) { throw "Insufficient clearance: $from -> $to" }
    Draw-Port 0 0
    Draw-Port $length 0
    Draw-Segment 5 0 21 0
    $g.DrawArc($pen,21,-11,22,22,90,180)
    Draw-Segment ($length-5) 0 ($length-22) 0
    $g.DrawEllipse($pen,($length-38),-8,16,16)
    $tip=$length-41
    Draw-Segment 35 0 $tip 0 $dash
    Draw-Segment ($tip-9) -5 $tip 0
    Draw-Segment ($tip-9) 5 $tip 0
    $g.Restore($state)
    if ($axis -eq 'up') {
        Write-Label $label ($pos+13+$label.Length*4.5) ($y-$length/2) 15
    } elseif ($axis -like 'v*') {
        $side=if($axis -eq 'vl'){-1}else{1}
        Write-Label $label ($pos+$side*(13+$label.Length*4.5)) ($y+84+$length/2) 15
    } else {
        $cx=if($axis -eq 'r'){($x+$w+$u)/2}else{($u+$z+$x)/2}
        Write-Label $label $cx ($pos-23) 15
    }
}
try {
    $g.Clear([Drawing.Color]::White)
    $g.SmoothingMode='AntiAlias'
    $g.TextRenderingHint='AntiAliasGridFit'
    $g.ScaleTransform($scale,$scale)
    if ($entry) {
        Draw-Component 12 $entry ($width-24) ($boundary-$entry) 'BackupCore' ''
        Draw-Segment 12 ($entry+57) ($width-12) ($entry+57)
    }
    foreach ($line in $lines) {
        if ($line -match '^component "(.+?)\\n(.+?)" as (\w+)') {
            $x,$y,$w=$boxes[$Matches[3]]
            Draw-Component $x $y $w 84 $Matches[1] $Matches[2]
        }
    }
    foreach ($line in $lines) {
        if ($line -match '^(\w+) \.\.> (\w+) : (.+)$') {
            $a,$b,$label=$Matches[1],$Matches[2],$Matches[3]
            $axis,$pos=$layout["$a-$b"]
            Draw-Usage $a $b $axis ([int]$pos) $label
        }
    }
    $bitmap.SetResolution($Dpi,$Dpi)
    $bitmap.Save($OutputPath,[Drawing.Imaging.ImageFormat]::Png)
} finally {
    $format.Dispose()
    $pen.Dispose()
    $dash.Dispose()
    $g.Dispose()
    $bitmap.Dispose()
}