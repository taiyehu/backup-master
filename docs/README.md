# BackupMaster 文档与报告构建说明

`docs/` 是工程文档、报告输入和 Word 模板的唯一来源。`docs/tmp/` 只放工作稿和调研记录，不进入最终提交。

## 1. 目录结构

```text
docs/
├─ README.md                    # 本文档
├─ requirements.md              # 需求分析说明书
├─ design.md                    # 系统设计文档
├─ testing.md                   # 软件测试报告
├─ report/                      # 报告专属输入与最终 DOCX
│  ├─ 00-front.json             # 封面、实验室、成员等前置字段
│  ├─ 07-ai-tools.md            # 七、AI 开发工具使用总结
│  ├─ 08-conclusion.md          # 八、实验结论
│  ├─ 09-reflection.md          # 九、总结及心得体会
│  ├─ 10-suggestions.md         # 十、改进建议
│  └─ export/                   # 生成的 DOCX（不提交）
│     └─ BackupMaster-report.docx
├─ diagrams/                    # PlantUML 源文件与导出图
│  ├─ *.puml                    # PlantUML 源文件
│  └─ export/*.png              # 供 Word 使用的导出图（不提交）
├─ assets/
│  ├─ images/                   # 截图、照片等位图
│  └─ templates/
│     ├─ 小组提交文档-实验报告模板.docx   # 课程原件，只读
│     ├─ report-skeleton.docx            # 报告装配骨架
│     └─ report-style.docx               # Pandoc 样式参考
├─ scripts/
│  ├─ make-report-templates.ps1 # 重建骨架与样式
│  ├─ build-report.ps1          # 生成报告 DOCX
│  └─ build-diagrams.ps1        # 导出 PlantUML 图表 PNG
└─ archive/
   └─ v0.6.0/                   # 冻结的历史版本，不参与当前构建
```

| 路径 | 说明 |
| --- | --- |
| `requirements.md`、`design.md`、`testing.md` | 长期维护的工程文档，同时作为报告正文来源 |
| `report/00-front.json` | 封面、实验室名称、成员姓名/学号；构建脚本直接读取 |
| `report/07`~`10` | 报告第七~十章，每个文件一章 |
| `report/export/` | 构建产物，默认被 `.gitignore` 排除 |
| `diagrams/` | PlantUML 源文件与导出 PNG；PNG 默认不提交，构建前重新生成 |
| `assets/images/` | GUI、测试、演示截图和其他位图 |
| `assets/templates/` | 课程模板原件、报告骨架、Pandoc 样式参考 |
| `scripts/` | 模板重建和报告构建脚本 |
| `archive/` | 历史版本快照，仅供查阅，不参与当前报告 |

## 2. 报告构建说明

### 2.1 前置条件

- PowerShell 5.1 或更高版本；
- Pandoc 已安装并加入 `PATH`；
- Java 运行时已安装并加入 `PATH`；仓库自带 `third/plantuml/plantuml.jar`（PlantUML 1.2026.10）用于本地渲染图表；
- Microsoft Word 已安装，构建脚本通过 Word COM 完成装配；
- 两个模板文件存在：`docs/assets/templates/report-skeleton.docx`、`report-style.docx`；课程模板原件仅在重建模板时需要。

### 2.2 构建入口

#### 2.2.1 构建报告 DOCX

在仓库根目录运行：

```powershell
.\docs\scripts\build-report.ps1
```

保留中间文件便于排查：

```powershell
.\docs\scripts\build-report.ps1 -KeepBody
```

默认会先调用 `build-diagrams.ps1 --all` 构建全部图表；图片已就绪时可跳过该步骤：

```powershell
.\docs\scripts\build-report.ps1 -SkipDiagrams
```

输出文件：

```text
docs/report/export/BackupMaster-report.docx
```

加 `-Pdf` 可在同一次 Word 装配中导出同名 PDF。加 `-Anonymous` 可隐藏组号、实验室和成员身份，不修改封面输入文件。核验版可使用 `-OutputDir docs/report/export/review` 单独存放。正式提交前填写 `00-front.json`，去掉 `-Anonymous` 再生成两种格式。

#### 2.2.2 构建图表 PNG

单独构建图表：

```powershell
.\docs\scripts\build-diagrams.ps1 requirements-functions
```

构建 `docs/diagrams/` 下的所有 PlantUML 源文件：

```powershell
.\docs\scripts\build-diagrams.ps1 --all
```

脚本使用 `third/plantuml/plantuml.jar` 本地渲染，把 PNG 输出到 `docs/diagrams/export/`，需要 Java 运行时。

图 2-1 使用固定布局。构建脚本识别图源中的 `fixed-components` 标记后，调用 `render-components.ps1`，用 Windows System.Drawing 根据构件声明、依赖和布局坐标绘制端口与接口。直接使用 PlantUML 只能预览构件依赖，报告用图以 `build-diagrams.ps1` 的输出为准。


### 2.3 输入文件

- `docs/requirements.md`
- `docs/design.md`
- `docs/testing.md`
- `docs/report/00-front.json`
- `docs/report/07-ai-tools.md` ~ `10-suggestions.md`
- `docs/assets/templates/report-skeleton.docx`
- `docs/assets/templates/report-style.docx`

### 2.4 构建流程

```text
report 输入（正文 / 07~10 / 00-front.json / 模板）
  → build-diagrams.ps1 --all（*.puml → export/*.png）
  → Pandoc 生成 content-*.docx
  → Word COM 装配 report-skeleton.docx（固定标题 + 书签）
  → docs/report/export/BackupMaster-report.docx
```



### 2.5 模板重建

只有课程模板更新或模板损坏时才需要重建：

```powershell
.\docs\scripts\make-report-templates.ps1
```

脚本会复制课程模板、删除示例内容、添加书签和样式，原始课程模板保持只读。

## 3. 写作约定

### 3.1 标题层级

- 每份工程文档以**一个** `#` 标题开头，例如 `# 需求分析说明书`；
- 文档内部使用 `##`、`###`、`####` 分层，不要跳级；
- 构建时 `##` 映射“标题 2”，`###` 映射“标题 3”，`####` 映射“标题 4”；
- 不要手工写 Word 自动编号；章节序号直接写在标题文本里，例如 `## 1. 任务概述`；
- 标题段落不要加项目符号或自动编号。

### 3.2 七~十

- 文件第一行必须是课程模板规定的一级标题，例如 `# 七、AI 开发工具使用总结：`；
- 标题文字不要改序号、不要增删冒号；
- 文件内用 `##`、`###` 分层，不要写第二个 `#`；
- 构建时脚本会去掉这个 `#` 标题，标题由骨架提供。

### 3.3 图表

PlantUML 源文件放在 `docs/diagrams/`，导出 PNG 放在 `docs/diagrams/export/`，使用 `build-diagrams.ps1` 本地渲染导出。

UML 图遵循 [OMG UML 2.5.1](https://www.omg.org/spec/UML/2.5.1) 的标准记法。

引用路径：

- 从 `docs/requirements.md` 等正文引用：`![图 2-1 核心类图](diagrams/export/class-domain.png)`；
- 从 `docs/report/07-ai-tools.md` 等尾章引用：`![图 7-1 工具界面](../diagrams/export/class-domain.png)`；
- 截图和其他位图放 `docs/assets/images/`，不要放进 `docs/diagrams/`。

### 3.4 表格与代码

- 表格使用简单 pipe table，避免复杂嵌套；
- 代码块使用 fenced code block 并标注语言；
- 构建后在 Word 中检查列宽和分页。

### 3.5 `00-front.json`

- 顶层只允许 `group`、`lab`、`members`，以及可选的 `course`、`project`；
- `members` 为 1~3 项，第一项必须是 `组长`，其余为 `组员`；
- `student_id` 必须是字符串，至少 8 位数字；
- 文件保存为 UTF-8，JSON 结构符号必须是英文半角。

### 3.6 不要写进 Markdown 的内容

- Word 分页符、页眉、页脚、目录；
- Word 自动编号；
- 本机绝对路径；
- 临时截图、测试归档和 `docs/tmp/` 中的工作稿。

`docs/archive/` 是冻结历史，不要为了当前报告修改其中的旧文档。
