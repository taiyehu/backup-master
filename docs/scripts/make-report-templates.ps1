# 生成 docs/assets/templates/report-skeleton.docx 和 report-style.docx。
# 课程模板只读，所有修改都在副本上进行；依赖 PATH 中的 Pandoc。
param(
    [string]$Root
)

if (-not $Root) { $Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot) }

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$W = 'http://schemas.openxmlformats.org/wordprocessingml/2006/main'
$R = 'http://schemas.openxmlformats.org/officeDocument/2006/relationships'
$CT = 'http://schemas.openxmlformats.org/package/2006/content-types'
$PKGREL = 'http://schemas.openxmlformats.org/package/2006/relationships'
$XMLNS = 'http://www.w3.org/XML/1998/namespace'

$templates = Join-Path $Root 'docs\assets\templates'
$courseTemplate = Join-Path $templates '小组提交文档-实验报告模板.docx'
$skeletonPath = Join-Path $templates 'report-skeleton.docx'
$stylePath = Join-Path $templates 'report-style.docx'
$work = Join-Path $Root 'docs\tmp\tplbuild'
New-Item -ItemType Directory -Force $work | Out-Null
if (-not (Get-Command pandoc -ErrorAction SilentlyContinue)) { throw 'Pandoc 未安装或不在 PATH 中' }

function New-WNs([xml]$xml) {
    $ns = New-Object System.Xml.XmlNamespaceManager($xml.NameTable)
    $ns.AddNamespace('w', $W) | Out-Null
    $ns.AddNamespace('r', $R) | Out-Null
    return ,$ns
}

function Update-Part {
    param(
        [string]$ZipPath,
        [string]$PartName,
        [scriptblock]$Mutate
    )
    $zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        $entry = $zip.GetEntry($PartName)
        if (-not $entry) { throw "Part not found: $PartName in $ZipPath" }
        $reader = New-Object System.IO.StreamReader($entry.Open(), [System.Text.Encoding]::UTF8)
        $text = $reader.ReadToEnd()
        $reader.Dispose()

        [xml]$xml = $text
        $ns = New-WNs $xml
        & $Mutate $xml $ns

        [void]$entry.Delete()
        $newEntry = $zip.CreateEntry($PartName, [System.IO.Compression.CompressionLevel]::Optimal)
        $settings = New-Object System.Xml.XmlWriterSettings
        $settings.Encoding = New-Object System.Text.UTF8Encoding($false)
        $settings.Indent = $false
        $settings.OmitXmlDeclaration = $false
        $writer = [System.Xml.XmlWriter]::Create($newEntry.Open(), $settings)
        $xml.Save($writer)
        $writer.Flush()
        $writer.Dispose()
    } finally {
        $zip.Dispose()
    }
}

function Add-TextPart {
    param([string]$ZipPath, [string]$PartName, [string]$Text)
    $zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        $entry = $zip.GetEntry($PartName)
        if ($entry) { [void]$entry.Delete() }
        $newEntry = $zip.CreateEntry($PartName, [System.IO.Compression.CompressionLevel]::Optimal)
        $writer = New-Object System.IO.StreamWriter($newEntry.Open(), (New-Object System.Text.UTF8Encoding($false)))
        $writer.Write($Text)
        $writer.Dispose()
    } finally {
        $zip.Dispose()
    }
}

function Remove-ZipEntries {
    param([string]$ZipPath, [string]$Pattern)
    $zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        foreach ($entry in @($zip.Entries)) {
            if ($entry.FullName -like $Pattern) { [void]$entry.Delete() }
        }
    } finally {
        $zip.Dispose()
    }
}

function New-BookmarkStart {
    param($Doc, $Ns, [int]$Id, [string]$Name)
    $node = $Doc.CreateElement('w', 'bookmarkStart', $W)
    [void]$node.SetAttribute('id', $W, [string]$Id)
    [void]$node.SetAttribute('name', $W, $Name)
    return $node
}

function New-BookmarkEnd {
    param($Doc, $Ns, [int]$Id)
    $node = $Doc.CreateElement('w', 'bookmarkEnd', $W)
    [void]$node.SetAttribute('id', $W, [string]$Id)
    return $node
}

function Add-EmptyBookmark {
    param($Doc, $Ns, $Paragraph, [int]$Id, [string]$Name)
    [void]$Paragraph.AppendChild((New-BookmarkStart $Doc $Ns $Id $Name))
    [void]$Paragraph.AppendChild((New-BookmarkEnd $Doc $Ns $Id))
}

function Add-BookmarkAround {
    param($Doc, $Ns, $Node, [int]$Id, [string]$Name)
    $parent = $Node.ParentNode
    [void]$parent.InsertBefore((New-BookmarkStart $Doc $Ns $Id $Name), $Node)
    [void]$parent.InsertAfter((New-BookmarkEnd $Doc $Ns $Id), $Node)
}

function New-RunWithText {
    param($Doc, $Ns, $SourceRun, [string]$Text)
    $run = $SourceRun.CloneNode($true)
    foreach ($t in @($run.SelectNodes('w:t', $Ns))) { [void]$run.RemoveChild($t) }
    $tNode = $Doc.CreateElement('w', 't', $W)
    if ($Text -match '^\s|\s$') { [void]$tNode.SetAttribute('space', $XMLNS, 'preserve') }
    $tNode.InnerText = $Text
    [void]$run.AppendChild($tNode)
    return $run
}

function Clear-SectionRow {
    param($Doc, $Ns, $Row, [int]$Id, [string]$Name, [string]$TitleText)
    $trPr = $Row.SelectSingleNode('w:trPr', $Ns)
    if ($trPr) {
        $height = $trPr.SelectSingleNode('w:trHeight', $Ns)
        if ($height) { [void]$trPr.RemoveChild($height) }
    }

    $cells = @($Row.SelectNodes('w:tc', $Ns))
    if ($cells.Count -eq 0) { throw "书签 $Name 所在行没有单元格" }
    $cell = $cells[0]
    $children = @($cell.ChildNodes)
    $title = $children | Where-Object { $_.LocalName -eq 'p' } | Select-Object -First 1
    if (-not $title) { throw "书签 $Name 所在行没有标题段落" }

    if ($TitleText) {
        $runs = @($title.SelectNodes('w:r', $Ns))
        $targetRun = $runs | Where-Object { $_.SelectSingleNode('w:t', $Ns) } | Select-Object -First 1
        if (-not $targetRun) { throw "书签 $Name 的标题没有文本" }
        $t = $targetRun.SelectSingleNode('w:t', $Ns)
        $t.InnerText = $TitleText
        if ($TitleText -match '^\s|\s$') { [void]$t.SetAttribute('space', $XMLNS, 'preserve') }
        foreach ($run in $runs) {
            if ($run -ne $targetRun) { [void]$title.RemoveChild($run) }
        }
        $lastBreak = $targetRun.SelectSingleNode('w:lastRenderedPageBreak', $Ns)
        if ($lastBreak) { [void]$targetRun.RemoveChild($lastBreak) }
    }

    foreach ($child in $children) {
        if ($child -ne $title -and $child.LocalName -ne 'tcPr') {
            [void]$cell.RemoveChild($child)
        }
    }

    $p = $Doc.CreateElement('w', 'p', $W)
    Add-EmptyBookmark $Doc $Ns $p $Id $Name
    [void]$cell.AppendChild($p)
}

function Replace-StyleElement {
    param($Doc, $Ns, [string]$StyleId, [string]$Xml)
    $old = $Doc.SelectSingleNode("//w:style[@w:styleId='$StyleId']", $Ns)
    $fragment = $Doc.CreateDocumentFragment()
    $fragment.InnerXml = $Xml
    $new = $fragment.FirstChild
    if ($old) {
        [void]$old.ParentNode.ReplaceChild($new, $old)
    } else {
        [void]$Doc.DocumentElement.AppendChild($new)
    }
}

function Replace-StylePPr {
    param($Doc, $Ns, $Style, [string]$InnerXml)
    $old = $Style.SelectSingleNode('w:pPr', $Ns)
    $fragment = $Doc.CreateDocumentFragment()
    $fragment.InnerXml = "<w:pPr xmlns:w=`"$W`">$InnerXml</w:pPr>"
    $new = $fragment.FirstChild
    if ($old) {
        [void]$Style.ReplaceChild($new, $old)
    } else {
        $rPr = $Style.SelectSingleNode('w:rPr', $Ns)
        if ($rPr) { [void]$Style.InsertBefore($new, $rPr) } else { [void]$Style.AppendChild($new) }
    }
}

function Replace-StyleRPr {
    param($Doc, $Ns, $Style, [string]$InnerXml)
    $old = $Style.SelectSingleNode('w:rPr', $Ns)
    $fragment = $Doc.CreateDocumentFragment()
    $fragment.InnerXml = "<w:rPr xmlns:w=`"$W`">$InnerXml</w:rPr>"
    $new = $fragment.FirstChild
    if ($old) {
        [void]$Style.ReplaceChild($new, $old)
    } else {
        [void]$Style.AppendChild($new)
    }
}

function Build-Skeleton {
    param([string]$Source, [string]$Output)

    if (-not (Test-Path -LiteralPath $Source)) { throw "Course template not found: $Source" }
    Copy-Item -LiteralPath $Source -Destination $Output -Force

    Update-Part $Output 'word/document.xml' {
        param($doc, $ns)

        $body = $doc.SelectSingleNode('//w:body', $ns)
        $table = $doc.SelectSingleNode('//w:tbl', $ns)
        if (-not $table) { throw '主表格未找到' }
        $rows = @($table.SelectNodes('w:tr', $ns))
        if ($rows.Count -lt 18) { throw "主表格行数异常：$($rows.Count)" }

        foreach ($bm in @($doc.SelectNodes('//w:bookmarkStart', $ns))) {
            $id = $bm.GetAttribute('id', $W)
            $end = $doc.SelectSingleNode("//w:bookmarkEnd[@w:id='$id']", $ns)
            [void]$bm.ParentNode.RemoveChild($bm)
            if ($end) { [void]$end.ParentNode.RemoveChild($end) }
        }

        $sectionRows = @(
            @{ Index = 10; Id = 100; Name = 'REQ_BODY';    Title = '需求分析说明书' },
            @{ Index = 11; Id = 101; Name = 'DESIGN_BODY'; Title = '系统设计文档' },
            @{ Index = 12; Id = 102; Name = 'TEST_BODY';   Title = '软件测试报告' },
            @{ Index = 13; Id = 103; Name = 'TAIL_7';      Title = '七、AI 开发工具使用总结：' },
            @{ Index = 14; Id = 104; Name = 'TAIL_8';      Title = '八、实验结论：' },
            @{ Index = 15; Id = 105; Name = 'TAIL_9';      Title = '九、总结及心得体会：' },
            @{ Index = 16; Id = 106; Name = 'TAIL_10';     Title = '十、对本实验过程及方法、手段的改进建议：' }
        )
        foreach ($spec in $sectionRows) {
            Clear-SectionRow $doc $ns $rows[$spec.Index] $spec.Id $spec.Name $spec.Title
        }

        $row1Cells = @($rows[0].SelectNodes('w:tc', $ns))
        $pGroup = $row1Cells[0].SelectSingleNode('w:p', $ns)
        $runGroup = $pGroup.SelectNodes('w:r', $ns) | Where-Object { $_.InnerText -eq 'XXX' } | Select-Object -First 1
        if (-not $runGroup) { throw '封面小组 XXX 占位未找到' }
        Add-BookmarkAround $doc $ns $runGroup 110 'GROUP'

        $pList = $row1Cells[1].SelectSingleNode('w:p', $ns)
        $runList = $pList.SelectSingleNode('w:r', $ns)
        if (-not $runList) { throw '成员列表占位未找到' }
        Add-BookmarkAround $doc $ns $runList 111 'MEMBER_LIST'

        $memberNames = @(
            'MEMBER_1_NAME', 'MEMBER_1_ID',
            'MEMBER_2_NAME', 'MEMBER_2_ID',
            'MEMBER_3_NAME', 'MEMBER_3_ID'
        )
        $memberId = 112
        for ($memberRow = 1; $memberRow -le 3; $memberRow++) {
            $cells = @($rows[$memberRow].SelectNodes('w:tc', $ns))
            if ($cells.Count -lt 2) { throw "成员行 $($memberRow + 1) 单元格数量异常" }
            Add-EmptyBookmark $doc $ns ($cells[0].SelectSingleNode('w:p', $ns)) $memberId $memberNames[($memberRow - 1) * 2]
            $memberId++
            Add-EmptyBookmark $doc $ns ($cells[1].SelectSingleNode('w:p', $ns)) $memberId $memberNames[($memberRow - 1) * 2 + 1]
            $memberId++
        }

        $labCell = @($rows[4].SelectNodes('w:tc', $ns))[0]
        Add-EmptyBookmark $doc $ns ($labCell.SelectSingleNode('w:p', $ns)) 130 'LAB'

        $projectCell = @($rows[5].SelectNodes('w:tc', $ns))[0]
        $pProject = $projectCell.SelectSingleNode('w:p', $ns)
        $runProject = $pProject.SelectNodes('w:r', $ns) | Where-Object { $_.InnerText -eq '文件备份软件' } | Select-Object -First 1
        if (-not $runProject) { throw '项目名称占位未找到' }
        Add-BookmarkAround $doc $ns $runProject 131 'PROJECT'

        $courseP = $doc.SelectNodes('//w:p', $ns) | Where-Object { $_.InnerText -like '*课程名称*' } | Select-Object -First 1
        if (-not $courseP) { throw '课程名称段落未找到' }
        $courseRun = $courseP.SelectNodes('w:r', $ns) | Where-Object { $_.InnerText -like '*软件开发综合实验*' } | Select-Object -First 1
        if (-not $courseRun) { throw '课程名称值未找到' }
        $runBefore = New-RunWithText $doc $ns $courseRun ' '
        $runName = New-RunWithText $doc $ns $courseRun '软件开发综合实验'
        $runAfter = New-RunWithText $doc $ns $courseRun ' '
        $parent = $courseRun.ParentNode
        [void]$parent.InsertBefore($runBefore, $courseRun)
        [void]$parent.InsertBefore($runName, $courseRun)
        [void]$parent.InsertAfter($runAfter, $courseRun)
        [void]$parent.RemoveChild($courseRun)
        Add-BookmarkAround $doc $ns $runName 132 'COURSE'

        $sectPr = $body.SelectSingleNode('w:sectPr', $ns)
        if (-not $sectPr) { throw 'sectPr 未找到' }
        foreach ($ref in @($sectPr.SelectNodes('w:footerReference', $ns))) { [void]$sectPr.RemoveChild($ref) }
        $footerRef = $doc.CreateElement('w', 'footerReference', $W)
        [void]$footerRef.SetAttribute('type', $W, 'default')
        [void]$footerRef.SetAttribute('id', $R, 'rIdFooter1')
        [void]$sectPr.PrependChild($footerRef)
    }

    Update-Part $Output 'word/styles.xml' {
        param($doc, $ns)

        foreach ($style in @($doc.SelectNodes("//w:style[starts-with(w:name/@w:val,'heading ')]", $ns))) {
            $numPr = $style.SelectSingleNode('w:pPr/w:numPr', $ns)
            if ($numPr) { [void]$style.pPr.RemoveChild($numPr) }
            $kn = $style.SelectSingleNode('w:pPr/w:keepNext', $ns)
            if ($kn) { [void]$style.pPr.RemoveChild($kn) }
            $auto = $style.SelectSingleNode('w:autoRedefine', $ns)
            if ($auto) { [void]$style.RemoveChild($auto) }
        }

        $h2 = $doc.SelectSingleNode("//w:style[@w:styleId='3']", $ns)
        Replace-StylePPr $doc $ns $h2 '<w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="1"/>'
        Replace-StyleRPr $doc $ns $h2 '<w:rFonts w:ascii="宋体" w:hAnsi="宋体" w:eastAsia="宋体" w:cs="宋体"/><w:b/><w:bCs/><w:sz w:val="28"/><w:szCs w:val="28"/>'

        $h3 = $doc.SelectSingleNode("//w:style[@w:styleId='4']", $ns)
        $h1 = $doc.SelectSingleNode("//w:style[@w:styleId='2']", $ns)
        $keepNext = $h1.SelectSingleNode('w:pPr/w:keepNext', $ns)
        if ($keepNext) { [void]$h1.pPr.RemoveChild($keepNext) }
        Replace-StylePPr $doc $ns $h3 '<w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="2"/>'
        Replace-StyleRPr $doc $ns $h3 '<w:rFonts w:ascii="宋体" w:hAnsi="宋体" w:eastAsia="宋体" w:cs="宋体"/><w:b/><w:bCs/><w:sz w:val="24"/><w:szCs w:val="24"/>'

        $h4 = $doc.SelectSingleNode("//w:style[@w:styleId='5']", $ns)
        Replace-StylePPr $doc $ns $h4 '<w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="3"/>'
        Replace-StyleRPr $doc $ns $h4 '<w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b/><w:bCs/><w:sz w:val="21"/><w:szCs w:val="21"/>'

        $h5 = $doc.SelectSingleNode("//w:style[@w:styleId='6']", $ns)
        Replace-StylePPr $doc $ns $h5 '<w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="4"/>'
        Replace-StyleRPr $doc $ns $h5 '<w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b/><w:bCs/><w:sz w:val="21"/><w:szCs w:val="21"/>'

        $h6 = $doc.SelectSingleNode("//w:style[@w:styleId='7']", $ns)
        Replace-StylePPr $doc $ns $h6 '<w:keepLines/><w:spacing w:before="60" w:after="60" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="5"/>'
        Replace-StyleRPr $doc $ns $h6 '<w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b/><w:bCs/><w:sz w:val="21"/><w:szCs w:val="21"/>'

        $caption = $doc.SelectSingleNode("//w:style[@w:styleId='12']", $ns)
        Replace-StylePPr $doc $ns $caption '<w:spacing w:before="60" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="center"/>'
        Replace-StyleRPr $doc $ns $caption '<w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b w:val="0"/><w:bCs w:val="0"/><w:i w:val="0"/><w:iCs w:val="0"/><w:sz w:val="21"/><w:szCs w:val="21"/>'
    }

    $footerXml = @"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<w:ftr xmlns:w="$W">
  <w:p>
    <w:pPr><w:jc w:val="center"/><w:rPr><w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体"/><w:sz w:val="18"/><w:szCs w:val="18"/></w:rPr></w:pPr>
    <w:r><w:rPr><w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体"/><w:sz w:val="18"/><w:szCs w:val="18"/></w:rPr><w:t xml:space="preserve">第 </w:t></w:r>
    <w:r><w:fldChar w:fldCharType="begin"/></w:r>
    <w:r><w:instrText xml:space="preserve"> PAGE </w:instrText></w:r>
    <w:r><w:fldChar w:fldCharType="separate"/></w:r>
    <w:r><w:t>1</w:t></w:r>
    <w:r><w:fldChar w:fldCharType="end"/></w:r>
    <w:r><w:t xml:space="preserve"> 页 共 </w:t></w:r>
    <w:r><w:fldChar w:fldCharType="begin"/></w:r>
    <w:r><w:instrText xml:space="preserve"> NUMPAGES </w:instrText></w:r>
    <w:r><w:fldChar w:fldCharType="separate"/></w:r>
    <w:r><w:t>1</w:t></w:r>
    <w:r><w:fldChar w:fldCharType="end"/></w:r>
    <w:r><w:t xml:space="preserve"> 页</w:t></w:r>
  </w:p>
</w:ftr>
"@
    Add-TextPart $Output 'word/footer1.xml' $footerXml

    Update-Part $Output 'word/_rels/document.xml.rels' {
        param($doc, $ns)
        $root = $doc.DocumentElement
        $exists = $root.SelectSingleNode("//*[local-name()='Relationship' and @Id='rIdFooter1']")
        if (-not $exists) {
            $rel = $doc.CreateElement('Relationship', $PKGREL)
            [void]$rel.SetAttribute('Id', 'rIdFooter1')
            [void]$rel.SetAttribute('Type', 'http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer')
            [void]$rel.SetAttribute('Target', 'footer1.xml')
            [void]$root.AppendChild($rel)
        }
    }

    Update-Part $Output '[Content_Types].xml' {
        param($doc, $ns)
        $root = $doc.DocumentElement
        $exists = $root.SelectSingleNode("//*[local-name()='Override' and @PartName='/word/footer1.xml']")
        if (-not $exists) {
            $override = $doc.CreateElement('Override', $CT)
            [void]$override.SetAttribute('PartName', '/word/footer1.xml')
            [void]$override.SetAttribute('ContentType', 'application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml')
            [void]$root.AppendChild($override)
        }
    }

    Remove-ZipEntries $Output 'word/media/*'

    Update-Part $Output 'word/_rels/document.xml.rels' {
        param($doc, $ns)
        $root = $doc.DocumentElement
        foreach ($rel in @($root.SelectNodes("*[local-name()='Relationship']"))) {
            if ($rel.GetAttribute('Type') -like '*/image') { [void]$root.RemoveChild($rel) }
        }
    }

    Update-Part $Output '[Content_Types].xml' {
        param($doc, $ns)
        $root = $doc.DocumentElement
        foreach ($node in @($root.SelectNodes("*[local-name()='Default']"))) {
            if ($node.GetAttribute('Extension') -match '^(png|jpe?g)$') { [void]$root.RemoveChild($node) }
        }
    }
}

function Build-Style {
    param([string]$Output)

    $refPath = Join-Path $work 'pandoc-reference.docx'
    & pandoc -o $refPath --print-default-data-file reference.docx
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $refPath)) { throw 'Pandoc 默认 reference.docx 生成失败' }
    Copy-Item -LiteralPath $refPath -Destination $Output -Force

    Update-Part $Output 'word/document.xml' {
        param($doc, $ns)

        $body = $doc.SelectSingleNode('//w:body', $ns)
        $sectPr = $body.SelectSingleNode('w:sectPr', $ns)
        if (-not $sectPr) { throw 'reference.docx 缺少 sectPr' }
        foreach ($child in @($body.ChildNodes)) {
            if ($child -ne $sectPr) { [void]$body.RemoveChild($child) }
        }
        $emptyP = $doc.CreateElement('w', 'p', $W)
        [void]$body.InsertBefore($emptyP, $sectPr)

        foreach ($name in @('pgSz', 'pgMar', 'cols', 'docGrid')) {
            foreach ($node in @($sectPr.SelectNodes("w:$name", $ns))) { [void]$sectPr.RemoveChild($node) }
        }

        $pgSz = $doc.CreateElement('w', 'pgSz', $W)
        [void]$pgSz.SetAttribute('w', $W, '11906')
        [void]$pgSz.SetAttribute('h', $W, '16838')
        [void]$sectPr.AppendChild($pgSz)

        $pgMar = $doc.CreateElement('w', 'pgMar', $W)
        [void]$pgMar.SetAttribute('top', $W, '1440')
        [void]$pgMar.SetAttribute('right', $W, '1800')
        [void]$pgMar.SetAttribute('bottom', $W, '1440')
        [void]$pgMar.SetAttribute('left', $W, '1800')
        [void]$pgMar.SetAttribute('header', $W, '851')
        [void]$pgMar.SetAttribute('footer', $W, '992')
        [void]$pgMar.SetAttribute('gutter', $W, '0')
        [void]$sectPr.AppendChild($pgMar)

        $cols = $doc.CreateElement('w', 'cols', $W)
        [void]$cols.SetAttribute('space', $W, '425')
        [void]$cols.SetAttribute('num', $W, '1')
        [void]$sectPr.AppendChild($cols)

        $grid = $doc.CreateElement('w', 'docGrid', $W)
        [void]$grid.SetAttribute('type', $W, 'lines')
        [void]$grid.SetAttribute('linePitch', $W, '312')
        [void]$grid.SetAttribute('charSpace', $W, '0')
        [void]$sectPr.AppendChild($grid)
    }

    Update-Part $Output 'word/styles.xml' {
        param($doc, $ns)

        foreach ($style in @($doc.SelectNodes("//w:style[starts-with(w:name/@w:val,'heading ')]", $ns))) {
            $keepNext = $style.SelectSingleNode('w:pPr/w:keepNext', $ns)
            if ($keepNext) { [void]$style.pPr.RemoveChild($keepNext) }
        }

        $oldDefaults = $doc.SelectSingleNode('//w:docDefaults', $ns)
        $fragment = $doc.CreateDocumentFragment()
        $fragment.InnerXml = @"
<w:docDefaults xmlns:w="$W">
  <w:rPrDefault><w:rPr><w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:sz w:val="21"/><w:szCs w:val="21"/><w:lang w:val="en-US" w:eastAsia="zh-CN" w:bidi="ar-SA"/></w:rPr></w:rPrDefault>
  <w:pPrDefault><w:pPr><w:spacing w:after="0" w:line="240" w:lineRule="auto"/></w:pPr></w:pPrDefault>
</w:docDefaults>
"@
        [void]$oldDefaults.ParentNode.ReplaceChild($fragment.FirstChild, $oldDefaults)

        $fonts = '<w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/>'

        Replace-StyleElement $doc $ns 'Normal' @"
<w:style xmlns:w="$W" w:type="paragraph" w:default="1" w:styleId="Normal">
  <w:name w:val="Normal"/><w:qFormat/>
  <w:pPr><w:widowControl/><w:spacing w:before="0" w:after="0" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/></w:pPr>
  <w:rPr>$fonts<w:sz w:val="21"/><w:szCs w:val="21"/><w:lang w:val="en-US" w:eastAsia="zh-CN" w:bidi="ar-SA"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'BodyText' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="BodyText">
  <w:name w:val="Body Text"/><w:basedOn w:val="Normal"/><w:link w:val="BodyTextChar"/><w:qFormat/>
  <w:pPr><w:spacing w:before="0" w:after="0" w:line="240" w:lineRule="auto"/><w:ind w:firstLine="420"/><w:jc w:val="both"/></w:pPr>
  <w:rPr>$fonts<w:sz w:val="21"/><w:szCs w:val="21"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'FirstParagraph' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="FirstParagraph">
  <w:name w:val="First Paragraph"/><w:basedOn w:val="BodyText"/><w:next w:val="BodyText"/><w:qFormat/>
  <w:pPr><w:ind w:firstLine="420"/></w:pPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Compact' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="Compact">
  <w:name w:val="Compact"/><w:basedOn w:val="BodyText"/><w:qFormat/>
  <w:pPr><w:spacing w:before="0" w:after="0" w:line="240" w:lineRule="auto"/><w:ind w:firstLine="0"/><w:jc w:val="both"/></w:pPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Table' @"
<w:style xmlns:w="$W" w:type="table" w:default="1" w:styleId="Table">
  <w:name w:val="Table"/><w:basedOn w:val="TableNormal"/><w:qFormat/>
  <w:tblPr>
    <w:tblInd w:w="0" w:type="dxa"/>
    <w:tblBorders>
      <w:top w:val="single" w:sz="4" w:space="0" w:color="auto"/>
      <w:left w:val="single" w:sz="4" w:space="0" w:color="auto"/>
      <w:bottom w:val="single" w:sz="4" w:space="0" w:color="auto"/>
      <w:right w:val="single" w:sz="4" w:space="0" w:color="auto"/>
      <w:insideH w:val="single" w:sz="4" w:space="0" w:color="auto"/>
      <w:insideV w:val="single" w:sz="4" w:space="0" w:color="auto"/>
    </w:tblBorders>
    <w:tblCellMar>
      <w:top w:w="0" w:type="dxa"/>
      <w:left w:w="108" w:type="dxa"/>
      <w:bottom w:w="0" w:type="dxa"/>
      <w:right w:w="108" w:type="dxa"/>
    </w:tblCellMar>
  </w:tblPr>
  <w:tblStylePr w:type="firstRow">
    <w:rPr><w:b/><w:bCs/></w:rPr>
    <w:tcPr><w:tcBorders><w:bottom w:val="single" w:sz="4" w:space="0" w:color="auto"/></w:tcBorders><w:vAlign w:val="center"/></w:tcPr>
  </w:tblStylePr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Heading1' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="Heading1">
  <w:name w:val="heading 1"/><w:basedOn w:val="Normal"/><w:next w:val="BodyText"/><w:link w:val="Heading1Char"/><w:uiPriority w:val="9"/><w:qFormat/>
  <w:pPr><w:keepLines/><w:spacing w:before="340" w:after="330" w:line="578" w:lineRule="auto"/><w:jc w:val="left"/><w:outlineLvl w:val="0"/></w:pPr>
  <w:rPr><w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b/><w:bCs/><w:sz w:val="28"/><w:szCs w:val="28"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Heading2' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="Heading2">
  <w:name w:val="heading 2"/><w:basedOn w:val="Normal"/><w:next w:val="BodyText"/><w:link w:val="Heading2Char"/><w:uiPriority w:val="9"/><w:qFormat/>
  <w:pPr><w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="1"/></w:pPr>
  <w:rPr><w:rFonts w:ascii="宋体" w:hAnsi="宋体" w:eastAsia="宋体" w:cs="宋体"/><w:b/><w:bCs/><w:sz w:val="28"/><w:szCs w:val="28"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Heading3' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="Heading3">
  <w:name w:val="heading 3"/><w:basedOn w:val="Normal"/><w:next w:val="BodyText"/><w:link w:val="Heading3Char"/><w:uiPriority w:val="9"/><w:qFormat/>
  <w:pPr><w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="2"/></w:pPr>
  <w:rPr><w:rFonts w:ascii="宋体" w:hAnsi="宋体" w:eastAsia="宋体" w:cs="宋体"/><w:b/><w:bCs/><w:sz w:val="24"/><w:szCs w:val="24"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Heading4' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="Heading4">
  <w:name w:val="heading 4"/><w:basedOn w:val="Normal"/><w:next w:val="BodyText"/><w:link w:val="Heading4Char"/><w:uiPriority w:val="9"/><w:qFormat/>
  <w:pPr><w:keepLines/><w:spacing w:before="120" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="both"/><w:outlineLvl w:val="3"/></w:pPr>
  <w:rPr><w:rFonts w:ascii="Times New Roman" w:hAnsi="Times New Roman" w:eastAsia="宋体" w:cs="Times New Roman"/><w:b/><w:bCs/><w:sz w:val="21"/><w:szCs w:val="21"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Caption' @"
<w:style xmlns:w="$W" w:type="paragraph" w:styleId="Caption">
  <w:name w:val="Caption"/><w:basedOn w:val="Normal"/><w:link w:val="BodyTextChar"/><w:qFormat/>
  <w:pPr><w:spacing w:before="60" w:after="120" w:line="240" w:lineRule="auto"/><w:jc w:val="center"/></w:pPr>
  <w:rPr>$fonts<w:b w:val="0"/><w:bCs w:val="0"/><w:i w:val="0"/><w:iCs w:val="0"/><w:sz w:val="21"/><w:szCs w:val="21"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'TableCaption' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="TableCaption">
  <w:name w:val="Table Caption"/><w:basedOn w:val="Caption"/><w:next w:val="BodyText"/>
  <w:pPr><w:keepNext/></w:pPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'ImageCaption' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="ImageCaption">
  <w:name w:val="Image Caption"/><w:basedOn w:val="Caption"/><w:next w:val="BodyText"/>
</w:style>
"@

        Replace-StyleElement $doc $ns 'Figure' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="Figure">
  <w:name w:val="Figure"/><w:basedOn w:val="Normal"/>
  <w:pPr><w:ind w:firstLine="0"/><w:jc w:val="center"/></w:pPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'CaptionedFigure' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="CaptionedFigure">
  <w:name w:val="Captioned Figure"/><w:basedOn w:val="Figure"/>
  <w:pPr><w:keepNext/><w:ind w:firstLine="0"/><w:jc w:val="center"/></w:pPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'VerbatimChar' @"
<w:style xmlns:w="$W" w:type="character" w:customStyle="1" w:styleId="VerbatimChar">
  <w:name w:val="Verbatim Char"/><w:basedOn w:val="BodyTextChar"/><w:qFormat/>
  <w:rPr><w:rFonts w:ascii="Consolas" w:hAnsi="Consolas" w:eastAsia="宋体" w:cs="Consolas"/><w:b w:val="0"/><w:bCs w:val="0"/><w:sz w:val="18"/><w:szCs w:val="18"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'BodyTextChar' @"
<w:style xmlns:w="$W" w:type="character" w:styleId="BodyTextChar">
  <w:name w:val="Body Text Char"/><w:basedOn w:val="DefaultParagraphFont"/><w:link w:val="BodyText"/>
  <w:rPr>$fonts<w:sz w:val="21"/><w:szCs w:val="21"/></w:rPr>
</w:style>
"@

        Replace-StyleElement $doc $ns 'SourceCode' @"
<w:style xmlns:w="$W" w:type="paragraph" w:customStyle="1" w:styleId="SourceCode">
  <w:name w:val="Source Code"/><w:basedOn w:val="BodyText"/><w:qFormat/>
  <w:pPr><w:keepLines/><w:shd w:val="clear" w:color="auto" w:fill="F2F2F2"/><w:spacing w:before="60" w:after="120" w:line="240" w:lineRule="auto"/><w:ind w:firstLine="0"/><w:jc w:val="left"/></w:pPr>
  <w:rPr><w:rFonts w:ascii="Consolas" w:hAnsi="Consolas" w:eastAsia="宋体" w:cs="Consolas"/><w:b w:val="0"/><w:bCs w:val="0"/><w:sz w:val="18"/><w:szCs w:val="18"/></w:rPr>
</w:style>
"@
    }
}

Build-Skeleton -Source $courseTemplate -Output $skeletonPath
Build-Style -Output $stylePath

Write-Output "Skeleton: $skeletonPath"
Write-Output "Style:    $stylePath"
