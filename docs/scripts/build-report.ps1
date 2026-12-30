[CmdletBinding()]
param(
    [string]$Requirements = 'docs/requirements.md',
    [string]$Design       = 'docs/design.md',
    [string]$Testing      = 'docs/testing.md',
    [string]$ReportDir    = 'docs/report',
    [string]$Skeleton     = 'docs/assets/templates/report-skeleton.docx',
    [string]$Style        = 'docs/assets/templates/report-style.docx',
    [string]$OutputDir    = 'docs/report/export',
    [string]$BuildDir     = 'build/report',
    [switch]$KeepBody,
    [switch]$Anonymous,
    [switch]$Pdf,
    [switch]$SkipDiagrams
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$docsDir = Join-Path $repoRoot 'docs'
$assetsDir = Join-Path $docsDir 'assets'

function Resolve-FromRoot([string]$Path) {
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}

function Assert-File([string]$Path, [string]$Label) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Label 不存在：$Path"
    }
    $item = Get-Item -LiteralPath $Path
    if ($item.Length -eq 0) {
        throw "$Label 为空：$Path"
    }
    return $item
}

function Assert-Markdown([string]$Path, [string]$Label) {
    [void](Assert-File $Path $Label)
    $text = Get-Content -LiteralPath $Path -Raw -Encoding UTF8
    if (-not $text -or $text.Trim().Length -eq 0) {
        throw "$Label 只有空白：$Path"
    }
}

function Get-H1Lines([string]$Path) {
    $lines = @()
    $inFence = $false
    foreach ($line in Get-Content -LiteralPath $Path -Encoding UTF8) {
        if ($line -match '^\s*```') {
            $inFence = -not $inFence
            continue
        }
        if (-not $inFence -and $line -match '^#\s+\S') {
            $lines += $line
        }
    }
    return ,$lines
}

function New-ContentMarkdown([string]$Source, [string]$Dest) {
    $result = New-Object System.Collections.Generic.List[string]
    $removed = $false
    $inFence = $false
    foreach ($line in Get-Content -LiteralPath $Source -Encoding UTF8) {
        if ($line -match '^\s*```') { $inFence = -not $inFence }
        if (-not $removed -and -not $inFence -and $line -match '^#\s+\S') {
            $removed = $true
            continue
        }
        $result.Add($line)
    }
    if (-not $removed) { throw "找不到一级标题：$Source" }
    [System.IO.File]::WriteAllLines($Dest, $result, (New-Object System.Text.UTF8Encoding($false)))
}

function Read-FrontJson([string]$Path) {
    [void](Assert-File $Path '00-front.json')
    $raw = Get-Content -LiteralPath $Path -Raw -Encoding UTF8
    try {
        $front = $raw | ConvertFrom-Json
    } catch {
        throw "00-front.json 解析失败：$($_.Exception.Message)"
    }

    if ($null -eq $front -or $front -isnot [pscustomobject]) {
        throw '00-front.json 顶层必须是 JSON 对象'
    }

    $allowed = @('group', 'lab', 'members', 'course', 'project')
    $unknown = @($front.PSObject.Properties.Name | Where-Object { $_ -notin $allowed })
    if ($unknown.Count -gt 0) {
        throw "00-front.json 含未知顶层字段：$($unknown -join '、')"
    }

    foreach ($key in @('group', 'lab', 'members')) {
        if ($null -eq $front.$key) { throw "00-front.json 缺少必填字段：$key" }
    }

    $group = [string]$front.group
    $lab = [string]$front.lab
    if ($front.group -isnot [string]) { throw '00-front.json 的 group 必须是字符串' }
    if ($front.lab -isnot [string]) { throw '00-front.json 的 lab 必须是字符串' }
    if ($group.Trim().Length -eq 0) { throw '00-front.json 的 group 不能为空' }
    if ($lab.Trim().Length -eq 0) { throw '00-front.json 的 lab 不能为空' }

    $rawMembers = @($front.members)
    if ($rawMembers.Count -lt 1 -or $rawMembers.Count -gt 3) {
        throw "00-front.json 的 members 必须是 1~3 项，当前为 $($rawMembers.Count) 项"
    }

    $members = @()
    for ($i = 0; $i -lt $rawMembers.Count; $i++) {
        $m = $rawMembers[$i]
        $memberUnknown = @($m.PSObject.Properties.Name | Where-Object { $_ -notin @('role', 'name', 'student_id') })
        if ($memberUnknown.Count -gt 0) {
            throw "members[$i] 含未知字段：$($memberUnknown -join '、')"
        }

        $role = [string]$m.role
        $name = [string]$m.name
        $sid = [string]$m.student_id
        if ($m.student_id -isnot [string]) { throw "members[$i].student_id 必须是字符串" }
        if ($role -notin @('组长', '组员')) { throw "members[$i].role 必须是组长或组员" }
        if ($i -eq 0 -and $role -ne '组长') { throw 'members 第一项必须是组长' }
        if ($i -gt 0 -and $role -ne '组员') { throw "members[$i] 必须是组员" }
        if ($name.Trim().Length -eq 0) { throw "members[$i].name 不能为空" }
        if ($sid -notmatch '^\d{8,}$') { throw "members[$i].student_id 必须是至少 8 位数字的字符串" }

        $members += [pscustomobject]@{
            Role      = $role
            Name      = $name.Trim()
            StudentId = $sid
        }
    }

    $course = $null
    $project = $null
    if ($front.PSObject.Properties.Name -contains 'course') {
        $course = [string]$front.course
        if ($course.Trim().Length -eq 0) { $course = $null }
    }
    if ($front.PSObject.Properties.Name -contains 'project') {
        $project = [string]$front.project
        if ($project.Trim().Length -eq 0) { $project = $null }
    }

    return [pscustomobject]@{
        Group   = $group.Trim()
        Lab     = $lab.Trim()
        Members = $members
        Course  = $course
        Project = $project
    }
}

function Invoke-Pandoc([string[]]$Arguments, [string]$Label) {
    $output = & pandoc @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "$Label 失败（pandoc 退出码 $LASTEXITCODE）：`n$($output -join [Environment]::NewLine)"
    }
    $resourceWarnings = @($output | Where-Object { $_ -match 'Could not fetch resource|Could not find image' })
    if ($resourceWarnings.Count -gt 0) {
        throw "$Label 找不到图片资源：`n$($resourceWarnings -join [Environment]::NewLine)"
    }
    $otherWarnings = @($output | Where-Object { $_ -match '\[WARNING\]' })
    if ($otherWarnings.Count -gt 0) {
        Write-Warning ($otherWarnings -join [Environment]::NewLine)
    }
}

function Assert-Bookmarks($Doc, $Front) {
    $required = @(
        'GROUP', 'LAB', 'MEMBER_LIST',
        'REQ_BODY', 'DESIGN_BODY', 'TEST_BODY',
        'TAIL_7', 'TAIL_8', 'TAIL_9', 'TAIL_10'
    )
    for ($i = 1; $i -le $Front.Members.Count; $i++) {
        $required += "MEMBER_${i}_NAME"
        $required += "MEMBER_${i}_ID"
    }
    if ($Front.Course) { $required += 'COURSE' }
    if ($Front.Project) { $required += 'PROJECT' }

    $missing = @($required | Where-Object { -not $Doc.Bookmarks.Exists($_) })
    if ($missing.Count -gt 0) {
        throw "模板缺少书签：$($missing -join '、')"
    }
}

function Set-BookmarkText($Doc, [string]$Name, [string]$Value) {
    if (-not $Doc.Bookmarks.Exists($Name)) {
        throw "模板缺少书签：$Name"
    }
    $Doc.Bookmarks.Item($Name).Range.Text = $Value
}

function Remove-UnusedMemberRows($Doc, [int]$MemberCount) {
    if ($MemberCount -ge 3) { return }
    if ($Doc.Tables.Count -lt 1) { return }

    $table = $Doc.Tables.Item(1)
    if ($table.Rows.Count -lt 4) {
        Write-Warning '成员表行数不足，未删除多余成员行'
        return
    }

    foreach ($rowIndex in @(4, 3)) {
        $memberIndex = $rowIndex - 1
        if ($memberIndex -le $MemberCount) { continue }
        $row = $table.Rows.Item($rowIndex)
        if ($row.Range.Text -notmatch '组员姓名') {
            Write-Warning "第 $rowIndex 行不是组员槽位，未删除"
            continue
        }
        [void]$row.Delete()
    }
}

function Remove-ReportHeaderRule($Doc) {
    # Word 装配后生成的空页眉会继承模板的段落下边框。仅修改工作副本的页眉样式。
    $wdStyleHeader = -32
    $wdBorderBottom = -3
    $wdLineStyleNone = 0
    $headerStyle = $Doc.Styles.Item($wdStyleHeader)
    $headerStyle.ParagraphFormat.Borders.Item($wdBorderBottom).LineStyle = $wdLineStyleNone
}

function Update-PageFields($Doc) {
    $Doc.Fields.Update() | Out-Null
    foreach ($section in $Doc.Sections) {
        foreach ($footer in $section.Footers) {
            $footer.Range.Fields.Update() | Out-Null
        }
    }
    $Doc.Repaginate()
}

function Assert-NoHeadingList($Doc) {
    for ($i = 1; $i -le $Doc.Paragraphs.Count; $i++) {
        $paragraph = $Doc.Paragraphs.Item($i)
        if ($paragraph.Style.NameLocal -like '标题*' -and $paragraph.Range.ListFormat.ListType -ne 0) {
            $text = ($paragraph.Range.Text -replace "`r|`a", ' ')
            if ($text.Length -gt 30) { $text = $text.Substring(0, 30) }
            throw "章节标题仍带项目符号或编号（第 $i 段）：$text"
        }
    }
}

$reqPath = Resolve-FromRoot $Requirements
$designPath = Resolve-FromRoot $Design
$testPath = Resolve-FromRoot $Testing
$reportDirPath = Resolve-FromRoot $ReportDir
$skeletonPath = Resolve-FromRoot $Skeleton
$stylePath = Resolve-FromRoot $Style
$outputDirPath = Resolve-FromRoot $OutputDir
$buildDirPath = Resolve-FromRoot $BuildDir
$frontPath = Join-Path $reportDirPath '00-front.json'
$diagramScriptPath = Join-Path $PSScriptRoot 'build-diagrams.ps1'

Write-Host '=== BackupMaster 报告构建 ==='

if (-not (Get-Command pandoc -ErrorAction SilentlyContinue)) {
    throw '未找到 pandoc，请先安装并加入 PATH'
}

Assert-Markdown $reqPath '需求分析文档'
Assert-Markdown $designPath '系统设计文档'
Assert-Markdown $testPath '软件测试文档'
[void](Assert-File $skeletonPath '报告骨架')
[void](Assert-File $stylePath '样式参考文件')
$front = Read-FrontJson $frontPath
if ($Anonymous) {
    $front.Group = '匿名核验版'
    $front.Lab = '不公开'
    $front.Members = @([pscustomobject]@{ Role = '组长'; Name = '匿名'; StudentId = '不公开' })
}

$bodyHeadings = @()
foreach ($path in @($reqPath, $designPath, $testPath)) {
    $h1 = Get-H1Lines $path
    if ($h1.Count -ne 1) { throw "正文文档必须且只能有一个一级标题：$path" }
    $bodyHeadings += ($h1[0] -replace '^#\s+', '').Trim()
}

$tailFiles = [ordered]@{
    '07-ai-tools.md'   = '七、AI 开发工具使用总结：'
    '08-conclusion.md' = '八、实验结论：'
    '09-reflection.md' = '九、总结及心得体会：'
    '10-suggestions.md' = '十、对本实验过程及方法、手段的改进建议：'
}
$tailPaths = @()
$tailHeadings = @()
foreach ($name in $tailFiles.Keys) {
    $path = Join-Path $reportDirPath $name
    Assert-Markdown $path "尾章 $name"
    $h1 = Get-H1Lines $path
    if ($h1.Count -ne 1) { throw "尾章必须且只能有一个一级标题：$path" }
    $heading = ($h1[0] -replace '^#\s+', '').Trim()
    if ($heading -ne $tailFiles[$name]) {
        throw "尾章标题不符合课程模板：$name 期望「$($tailFiles[$name])」，实际「$heading」"
    }
    $tailPaths += $path
    $tailHeadings += $heading
}

$sections = @(
    @{ Bookmark = 'REQ_BODY';    Source = $reqPath;    Name = 'requirements'; Label = '需求分析正文' },
    @{ Bookmark = 'DESIGN_BODY'; Source = $designPath; Name = 'design';       Label = '系统设计正文' },
    @{ Bookmark = 'TEST_BODY';   Source = $testPath;   Name = 'testing';      Label = '软件测试正文' }
)
for ($i = 0; $i -lt $tailPaths.Count; $i++) {
    $sectionNumber = 7 + $i
    $sections += @{
        Bookmark = "TAIL_$sectionNumber"
        Source   = $tailPaths[$i]
        Name     = "tail-$sectionNumber"
        Label    = $tailHeadings[$i]
    }
}

New-Item -ItemType Directory -Force $outputDirPath | Out-Null
New-Item -ItemType Directory -Force $buildDirPath | Out-Null

$generatedFiles = @()
$runId = [guid]::NewGuid().ToString('N')
$workDocPath = Join-Path $buildDirPath "BackupMaster-report-work-$runId.docx"
$docxPath = Join-Path $outputDirPath 'BackupMaster-report.docx'
$resourcePath = "$docsDir;$assetsDir"

$allMarkdown = @($reqPath, $designPath, $testPath) + $tailPaths
foreach ($path in $allMarkdown) {
    if ((Get-Content -LiteralPath $path -Raw -Encoding UTF8) -match 'ZZ-') {
        Write-Warning "输入仍含测试标记 ZZ-：$path"
    }
}
if ($front.Group -eq '第 3 组' -or ($front.Members.Name -contains '张三')) {
    Write-Warning '00-front.json 仍是示例数据，正式提交前请替换'
}

foreach ($path in @($docxPath)) {
    if (Test-Path -LiteralPath $path) {
        try {
            $stream = [System.IO.File]::Open($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
            $stream.Dispose()
        } catch {
            $wordIds = @(Get-Process WINWORD -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
            if ($wordIds.Count -gt 0) {
                $hint = "检测到 WINWORD 进程（PID: $($wordIds -join ', ')）。请关闭 Word；如果没有可见窗口，结束该残留进程。"
            } else {
                $hint = '请检查资源管理器预览窗格、杀毒软件或云同步是否占用了该文件。'
            }
            throw "输出文件被占用：$path`n$hint"
        }
    }
}

if ($SkipDiagrams) {
    Write-Host '[1/5] 跳过图表构建（-SkipDiagrams）'
} else {
    Write-Host '[1/5] 构建图表 ...'
    if (-not (Test-Path -LiteralPath $diagramScriptPath -PathType Leaf)) {
        throw "图表构建脚本不存在：$diagramScriptPath"
    }
    & $diagramScriptPath --all
    if ($LASTEXITCODE -ne 0) {
        throw "图表构建失败（退出码 $LASTEXITCODE）"
    }
}

Write-Host '[2/5] Pandoc 生成分节正文 ...'
foreach ($section in $sections) {
    $contentMd = Join-Path $buildDirPath ("content-$($section.Name).md")
    $contentDocx = Join-Path $buildDirPath ("content-$($section.Name).docx")
    New-ContentMarkdown $section.Source $contentMd
    $contentArgs = @(
        $contentMd,
        "--reference-doc=$stylePath",
        "--resource-path=$resourcePath",
        '-o', $contentDocx
    )
    Invoke-Pandoc -Arguments $contentArgs -Label "$($section.Label)生成"
    [void](Assert-File $contentDocx "生成的 content-$($section.Name).docx")
    $section.Docx = $contentDocx
    $section.ContentMd = $contentMd
    $generatedFiles += $contentMd, $contentDocx
}

$memberList = ($front.Members | ForEach-Object {
    "$($_.Role) $($_.Name)（$($_.StudentId)）"
}) -join '、'

$word = $null
$doc = $null
$success = $false
$pages = 0

try {
    Write-Host '[3/5] 打开骨架副本 ...'
    Copy-Item -LiteralPath $skeletonPath -Destination $workDocPath -Force

    $word = New-Object -ComObject Word.Application
    $word.Visible = $false
    $word.DisplayAlerts = 0

    $doc = $word.Documents.Open($workDocPath, $false, $false)
    if ($doc.ReadOnly) {
        throw 'Word 以只读方式打开了工作副本，请检查文件是否被占用'
    }

    Assert-Bookmarks $doc $front

    Write-Host '[4/5] 回填前置字段并装配正文 ...'
    Set-BookmarkText $doc 'GROUP' $front.Group
    Set-BookmarkText $doc 'LAB' $front.Lab
    Set-BookmarkText $doc 'MEMBER_LIST' $memberList
    for ($i = 0; $i -lt $front.Members.Count; $i++) {
        $member = $front.Members[$i]
        $n = $i + 1
        Set-BookmarkText $doc "MEMBER_${n}_NAME" $member.Name
        Set-BookmarkText $doc "MEMBER_${n}_ID" $member.StudentId
    }
    if ($front.Course) { Set-BookmarkText $doc 'COURSE' $front.Course }
    if ($front.Project) { Set-BookmarkText $doc 'PROJECT' $front.Project }

    Remove-UnusedMemberRows $doc $front.Members.Count

    foreach ($section in $sections) {
        $doc.Bookmarks.Item($section.Bookmark).Range.InsertFile($section.Docx)
    }

    Remove-ReportHeaderRule $doc
    Update-PageFields $doc
    Assert-NoHeadingList $doc

    $one = $null
    for ($i = 1; $i -le $doc.Paragraphs.Count; $i++) {
        $paragraph = $doc.Paragraphs.Item($i)
        if ($paragraph.Range.Text.StartsWith('一、实验室名称', [System.StringComparison]::Ordinal)) {
            $one = $paragraph
            break
        }
    }
    if (-not $one) { throw '装配后找不到“一、实验室名称”' }

    $coverText = $doc.Range(0, $one.Range.End).Text
    if ($coverText.Contains('XXX')) { throw '封面仍残留 XXX 占位' }

    $expected = @($front.Group, $front.Lab, $memberList)
    foreach ($member in $front.Members) {
        $expected += $member.Name
        $expected += $member.StudentId
    }
    foreach ($value in $expected) {
        if (-not $coverText.Contains([string]$value)) {
            throw "封面未写入期望值：$value"
        }
    }

    $fullText = $doc.Content.Text
    foreach ($heading in @($bodyHeadings + $tailHeadings)) {
        if ($heading -and -not $fullText.Contains($heading)) {
            throw "装配后找不到标题：$heading"
        }
    }

    $pages = $doc.ComputeStatistics(2)
    if ($pages -lt 1) { throw '装配后的文档页数异常' }

    Write-Host "[5/5] 保存 DOCX（$pages 页）..."
    $doc.Save()
    if ($Pdf) {
        $doc.ExportAsFixedFormat([IO.Path]::ChangeExtension($workDocPath, 'pdf'), 17)
    }
    $doc.Close(0)
    $doc = $null
    try {
        Copy-Item -LiteralPath $workDocPath -Destination $docxPath -Force
        if ($Pdf) {
            Copy-Item -LiteralPath ([IO.Path]::ChangeExtension($workDocPath, 'pdf')) -Destination ([IO.Path]::ChangeExtension($docxPath, 'pdf')) -Force
        }
    } catch {
        throw "无法写入输出文件，请关闭 Word 或检查文件占用：$docxPath`n$($_.Exception.Message)"
    }

    $success = $true
} finally {
    if ($doc) {
        try { $doc.Close(0) } catch { }
        try { [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($doc) } catch { }
        $doc = $null
    }
    if ($word) {
        try { $word.Quit() } catch { }
        try { [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($word) } catch { }
        $word = $null
    }
    [GC]::Collect()
    [GC]::WaitForPendingFinalizers()

    if ($success -and -not $KeepBody) {
        Remove-Item -LiteralPath (@($generatedFiles) + @($workDocPath)) -Force -ErrorAction SilentlyContinue
    } elseif (-not $success) {
        Write-Host "构建失败，中间文件保留在：$buildDirPath" -ForegroundColor Yellow
    }
}

Write-Host ''
Write-Host '构建完成' -ForegroundColor Green
Write-Host "DOCX: $docxPath"
Write-Host "页数: $pages"
if ($KeepBody) {
    Write-Host "中间文件: $buildDirPath"
}
