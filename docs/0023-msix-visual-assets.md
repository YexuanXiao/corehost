# 0023 MSIX 图标资源与 resources.pri

## 结论

MSIX 中的图标不是“只要有一个 PNG 就行”。任务栏无底色图标、设置中的
“应用和功能”图标、开始菜单磁贴和 Store 展示分别依赖 manifest 中的资源名、
带 qualifier 的具体 PNG，以及把这些 PNG 关联回资源名的 `resources.pri`。

当前 `msix/Assets` 保留的文件必须保持下面这 14 个：

```text
Square44x44Logo.png
Square44x44Logo.targetsize-16_altform-unplated.png
Square44x44Logo.targetsize-24_altform-unplated.png
Square44x44Logo.targetsize-32_altform-unplated.png
Square44x44Logo.targetsize-48_altform-unplated.png
Square44x44Logo.targetsize-256_altform-unplated.png
Square44x44Logo.targetsize-16_altform-lightunplated.png
Square44x44Logo.targetsize-24_altform-lightunplated.png
Square44x44Logo.targetsize-32_altform-lightunplated.png
Square44x44Logo.targetsize-48_altform-lightunplated.png
Square44x44Logo.targetsize-256_altform-lightunplated.png
Square150x150Logo.png
Wide310x150Logo.png
StoreLogo.png
```

`resources.pri` 是打包过程中生成的资源索引，必须进入最终 MSIX。

## 这些文件分别负责什么

manifest 使用不带 qualifier 的资源名，例如：

```xml
<Logo>Assets\StoreLogo.png</Logo>
Square150x150Logo="Assets\Square150x150Logo.png"
Square44x44Logo="Assets\Square44x44Logo.png"
Wide310x150Logo="Assets\Wide310x150Logo.png"
```

实际基础文件使用无 qualifier 名称，targetsize 部分使用 targetsize 和 alternate
form qualifier。

### Square44x44Logo

`Square44x44Logo` 是 Windows 用来显示应用列表、设置中的“应用和功能”、
任务栏图标、Alt+Tab 图标的主要资源。

| 文件 | 作用 |
|---|---|
| `Square44x44Logo.png` | 不带 qualifier 的基础文件；manifest 直接引用的资源名，也是无法匹配更具体 qualifier 时的回退 |
| `Square44x44Logo.targetsize-16_altform-unplated.png` | targetsize 16 的无底色版本 |
| `Square44x44Logo.targetsize-24_altform-unplated.png` | targetsize 24 的无底色版本 |
| `Square44x44Logo.targetsize-32_altform-unplated.png` | targetsize 32 的无底色版本 |
| `Square44x44Logo.targetsize-48_altform-unplated.png` | targetsize 48 的无底色版本 |
| `Square44x44Logo.targetsize-256_altform-unplated.png` | targetsize 256 的无底色版本 |
| `Square44x44Logo.targetsize-*_altform-lightunplated.png` | 浅色主题任务栏/轻色背景使用的无底色版本，覆盖相同的 16、24、32、48、256 尺寸 |

`altform-unplated` 和 `altform-lightunplated` 是任务栏无底色的关键。没有
`unplated` 变体时，Windows 会在图标后面绘制应用磁贴的底板，任务栏图标因此
出现一个额外的有色方块。只有 `unplated` 而没有 `lightunplated` 时，在浅色
任务栏中仍可能回退到带底板或错误的主题资源。

targetsize 16、24、32、48 覆盖任务栏、Alt+Tab、窗口标题和小尺寸系统显示；
256 覆盖高 DPI 或被系统放大显示的图标。缺少某个尺寸时，Windows 会回退到
其他尺寸或带底板的默认资源，图标会缩小、模糊或出现底色。

`Square44x44Logo.png` 是 44x44 的基础文件；manifest 直接引用
`Assets\Square44x44Logo.png`。无 qualifier 文件是默认的基础资源。

**注意：`Square44x44Logo.png` 必须存在，不能用带 scale 后缀的变体替代。** 只
提供带 scale 后缀的文件而不提供无 qualifier 文件时，设置应用中的“应用和功能”
列表不会显示图标。当前资产集使用无 qualifier 文件。

### Square150x150Logo、Wide310x150Logo、StoreLogo

这三类文件不是任务栏无底色图标的选择来源，但 manifest 中声明了它们：

| 文件 | manifest 位置与用途 |
|---|---|
| `Square150x150Logo.png` | `VisualElements/Square150x150Logo`，开始菜单普通磁贴 |
| `Wide310x150Logo.png` | `DefaultTile/Wide310x150Logo`，宽磁贴 |
| `StoreLogo.png` | `Properties/Logo`，包/Store 展示图标 |

## 为什么必须有 resources.pri

manifest 中的资源名是不带 qualifier 的；文件中的 qualifier 必须由 Windows
资源系统解析：

```text
manifest: Assets\Square44x44Logo.png
实际候选: Assets\Square44x44Logo.png（无 qualifier 基础文件）
          Assets\Square44x44Logo.targetsize-24_altform-unplated.png
          Assets\Square44x44Logo.targetsize-24_altform-lightunplated.png
          ...
```

`resources.pri` 就是这份“资源名 → 基础文件和带 qualifier 候选文件”的索引。它使：

- manifest 的 `Assets\Square44x44Logo.png` 在运行时能选择到 targetsize 和
  alternate form 资源；
- 任务栏在需要无底色图标时能够找到 `targetsize-*_altform-unplated.png`
  或 `lightunplated`；
- `Square150x150Logo`、`Wide310x150Logo`、`StoreLogo` 的无 qualifier 基础文件
  能够和它们的资源项一起建立索引。

没有 `resources.pri` 时，manifest 引用的基础文件仍然可以打包，但 Windows
缺少 targetsize/alternate form 的资源索引：

- 当前 manifest 的 `Assets\Square44x44Logo.png`、`Assets\Square150x150Logo.png`、
  `Assets\StoreLogo.png`、`Assets\Wide310x150Logo.png` 基础文件都存在，因此
  `makeappx` 可以完成打包；
- Windows 无法可靠选择 targetsize 和 unplated 变体，任务栏可能使用无 qualifier
  的基础图标，从而回退到带底板的默认图标；
- 设置应用仍然依赖 `Square44x44Logo.png` 基础文件；该文件缺失时，即使存在带
  scale 后缀的变体，设置中的“应用和功能”列表也不会显示图标。

## priconfig.xml

[priconfig.xml](../msix/priconfig.xml) 只保留解析这些图像资源所需的最小配置：

```xml
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<resources targetOsVersion="10.0.0" majorVersion="1">
  <index root="\" startIndexAt="\">
    <default>
      <qualifier name="Language" value="en-US"/>
      <qualifier name="Scale" value="100"/>
      <qualifier name="TargetSize" value="256"/>
    </default>
    <indexer-config type="folder" foldernameAsQualifier="true" filenameAsQualifier="true" qualifierDelimiter="."/>
  </index>
</resources>
```

- `Language=en-US`：`makepri` 必须知道默认语言。
- `Scale`：基础缩放的默认 qualifier。
- `TargetSize=256`：targetsize 资源的默认值。
- `folder` indexer：解析文件名中的 `scale-*`、`targetsize-*` 和
  `altform-*` qualifier。

`resources.pri` 不进源代码，由打包步骤使用这个配置生成，并放入 MSIX 根目录。

## 如何生成这些文件

以下步骤要求在 Visual Studio Developer PowerShell 中执行；`makeappx`、
`makepri` 和 winappcli 来自该环境。

### 1. 从 SVG 生成 PNG

源图是：

```text
corehost\corehost.svg
```

用一个已有的有效 manifest 生成图片资源。通常使用已构建的 stage manifest：

```powershell
winapp manifest update-assets corehost\corehost.svg `
  --manifest build\Release\msix\stage\AppxManifest.xml `
  --light-image corehost\corehost.svg
```

该命令会在 manifest 所在目录的 `Assets` 下生成完整资源集，包括本文不需要的
其他 scale、targetsize、theme 变体。只把下面这些文件复制到 `msix\Assets`：

- `Square44x44Logo.png`：原样复制；
- `Square150x150Logo.png`：原样复制；
- `Wide310x150Logo.png`：原样复制；
- `StoreLogo.png`：原样复制；
- targetsize 16、24、32、48、256 的 unplated 和 lightunplated 文件。

`--light-image` 传入同一个 SVG，用于生成 `_altform-lightunplated` 变体。
winappcli 的无 qualifier 基准图正好对应当前无 qualifier 的 base 文件。

复制完成后，`msix\Assets` 应只包含本文开头列出的 14 个 PNG。

### 2. 生成 resources.pri 并打包

正常构建直接运行：

```powershell
cmake --build build --target msix
```

[Package.cmake](../msix/Package.cmake) 会：

1. 清理并重新创建 `build\Release\msix\stage`；
2. 复制 manifest、Shell Extension、`corehostw.exe`、proxy DLL 和 Assets；
3. 用 `priconfig.xml` 执行 `makepri new`，生成 `stage\resources.pri`；
4. 用 `makeappx pack` 生成：

```text
build\Release\msix\CoreHost.msix
```

需要手工复现资源索引时，等价的核心命令是：

```powershell
makepri new `
  /pr build\Release\msix\stage `
  /cf msix\priconfig.xml `
  /of build\Release\msix\stage\resources.pri `
  /in build\Release\msix\stage\AppxManifest.xml `
  /o
```

`resources.pri` 必须和 `AppxManifest.xml`、Assets 一起存在于最终 MSIX 中。

## 验证清单

- `msix\Assets` 恰好包含 14 个 PNG；
- `Square44x44Logo` 存在无 qualifier 的 base 文件，以及 16/24/32/48/256 的
  unplated 和 lightunplated 版本；
- 当前资产集不包含带 scale 后缀的基础 logo 文件；
- `Square44x44Logo.png` 必须保留；不能只保留带 scale 后缀的变体，
  否则设置应用不显示图标；
- `makeappx` 打包成功；
- 最终 MSIX 根目录包含 `resources.pri`；
- `makepri new` 无警告地完成，并列出 Scale、TargetSize
  256/16/24/32/48、AlternateForm LIGHTUNPLATED/UNPLATED；
- 安装后任务栏图标没有额外的应用磁贴底板，设置应用的“应用和功能”列表能够
  显示图标。
