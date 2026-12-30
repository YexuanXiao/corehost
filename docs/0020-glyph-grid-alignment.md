# 0020 字形对齐终端网格（仅横向）

> 状态：已实现。定位公式、边界条件和当前实现状态以本文为准。

## 范围

目标是在 DWrite 完成复杂文本 shaping 后，让字形以终端 cell 网格为位置基准，而不是
以 DWrite 字体推进或上一个 glyph 的位置为基准。只处理横向位置；纵向继续使用现有
baseline、ascent、scroll 偏移，不做行网格对齐。唯一的纵向副作用是决策 10 的整体
缩放会按同一比例缩小 glyph ink 高度，但不会改变 baseline、行高或 ascent。

目标不是让字体/Unicode 的 shaping 结果变得“精确”，而是让每个 glyph/group 的横向
定位基准来自它所属的终端 cell；glyph ink、bearing 和 advance 的字体差异被允许，
只要定位原点受网格控制。决策 10 在 advance 超过 cell 时缩小整个 glyph run，以限制
advance 差异；包含 split cell 的 run 仍不缩放。

对齐只约束字形定位原点，不裁切字形像素：

- glyph 的 ink 可以超出自己的 cell。
- 不通过把 glyph 移到别的 cell 来塞进格子；当一个 group 的自然 advance 超过其
  cell 宽度时，按决策 10 对所属 glyph run 整体等比例缩小。
- 不因为前一个 group 的宽、advance、kerning 或 ligature 而改变后一个 group 的目标位置。
  group 内部 glyph 作为连写整体，不作为独立定位目标。
- 整体缩放会改变 glyph ink 的绝对大小；除该规则外，纵向 baseline、行高、ascent 和
  scroll 偏移不变。

## 已确认的行为决策

1. Arabic 连写中即使每个 cluster 各自对应一个 glyph，也把连写序列作为一个定位组。
2. 单 cluster 单 glyph 使用 glyph origin 对齐 cell 左边界；保持字体设计的 bearing，
   像素可以超出 cell。对 RTL，origin 语义按决策 5 归一化为视觉左边缘。
3. 一个 glyph 跨多个 cell 时，使用经过 Bidi 重排后的**视觉最小列**的左边界作为锚点。
4. 连写序列的边界采用 **DWrite glyph run + 空白/障碍 + 字体/style/bidi 运行边界**，
   不引入 Unicode Joining_Type 表。
5. RTL / odd bidi level 的 DWrite baseline origin 在文本右侧。本方案使用**视觉
   advance box 左边缘**作为归一化后的定位锚点，而不是把 DWrite 的书写方向 origin
   直接放到 cell 左边界。LTR 下两者一致。
6. 简单 cell（一个 cluster 一个简单 glyph）仍按各自的 cell 独立定位；只有 complex
   cell 的连写单元才合并成组。这是满足“单 cluster 单 glyph 必须出现在自己 cell”
   所必需的补充规则。
7. 连写优先级高于单个 glyph 的 cell 对齐：一个跨多个 cell 的 glyph 之后的相邻
   complex glyph 可以继续留在同一个定位组内，不强制在该 glyph 后断组；只有空白、
   障碍、运行边界、simple 插入等才结束 group。group 之后的下一组仍以自己的 cell
   为锚点。这样既优先保证连写不被切断，也避免额外的边界判断。
8. 屏幕 buffer 的 cell 是逻辑顺序存储。网格对齐使用 **Bidi 重排后的视觉 cell 列**，
   而不是逻辑列；否则 RTL 词的视觉顺序会反转。DWrite glyph run 的 `bidiLevel` 赋予
   每个 cell，再按 UBA L2 的区间反转规则得到视觉 cell 顺序。一个逻辑 cell 可能因此
   显示在镜像后的另一个视觉列。
9. 如果 DWrite 因字体回退/style/emoji 把同一个 cell 的文本拆进多个 glyph run，
   该 cell 的 glyph 保留 DWrite 原始定位，不参与网格平移；包含该 cell 的 positioning
   group 整体不调整，避免把同一 cluster 拆开。其他不含该 cell 的 group 继续对齐。
   包含 split cell 的 glyph run 也不参与决策 10 的整体缩放。
10. DWrite glyph run 整体缩放：
    - 以 positioning group 的自然 advance 与其 cell 宽度比较，按 advance 计算所需比例；
    - 一个 glyph run 只有一个 scale，取该 run 内所有 group 所需比例的最小值并限制为
      不超过 1；因此一个 group 的缩放可能受同 run 其他 group 影响，但每个 group 的目标
      位置仍只由自己的 cell 锚点决定；
    - 缩放包括 `fontEmSize`、glyph advances 和 glyph offsets（含 ascenderOffset），
      保持 glyph indices 和 shaping 结果不变；
    - 先对所有 group 计算 scale，再缩放整个 run，更新 group 的缩放后自然左边缘，最后
      执行各自的 cell 对齐平移；
    - 包含 split cell 的 glyph run 不缩放；
    - 不设置额外的最小 scale 或放大路径，按 advance 直接 fit。

## 术语和不变量

- **cell**：终端屏幕上的一个逻辑列。cell 宽度为 `cell_advance`。屏幕 buffer 按逻辑
  顺序存储；列 `c` 的初始列宽位置是 `c * cell_advance`。宽度为 2 的 cell 占用两个
  列槽，continuation cell 不产生新文本。
- **视觉 cell 列**：一个复杂 run 内，所有非 continuation cell 按 DWrite 给出的
  `bidiLevel` 做 UBA L2 反转后，按 cell 宽度累计得到的列号。RTL 的定位锚点使用这个
  列号，而不是屏幕 buffer 的逻辑列号。
- **cluster**：`screen::cell` 存储的一个 grapheme cluster。一个 cluster 可能对应一个
  或多个 UTF-16 code unit，也可能对应零个、一个或多个 DWrite glyph。
- **glyph unit**：由同一个 cluster（或多个 cluster 组成的 ligature）产生的一组 glyph。
  这些 glyph 之间的相对位置、连笔和 mark 关系必须保持不变，不能拆开定位；整体 run
  缩放时它们按同一比例缩小。
- **positioning group**：一次整体平移的 glyph 集合。组内保留 DWrite 生成的 advances、
  offsets 和连写关系；网格平移不跨组继承。整体缩放可以让同 run 的 group 使用同一个
  scale，但各 group 的目标位置仍由自己的 anchor cell 决定。
- **anchor cell**：group 中**视觉列最小**的源 cell。group 的目标横向位置是它的
  视觉左边界。
- **run**：`renderer_complex_run_state::run`，对应一个连续 shaping segment。

不变量：

- 一个 glyph 必须且只能属于一个 positioning group。
- group 的锚点是 source cluster 的视觉最小列，不是前一个 group 的结束位置。
- group 内部 glyph 之间的相对几何信息来自 DWrite；网格对齐不改变它们，只有决策 10
  的整 run 等比缩放会改变绝对大小并保持相对比例。
- 任意 group 的目标定位不依赖其他 group 的最终位置，也不依赖 glyph 累计 advance；
  但同 run 的整体 scale 取所有 group 所需 scale 的最小值，因此 glyph 大小可能受同 run
  其他 group 影响。
- 字体、DPI、cell advance 或 style shaping 变化使缓存失效后重新计算定位。
- 对内部不一致使用断言；Release 中不保留自动修正或 fallback 路径。

## 当前实现

### 文本构造

`renderer_complex_run_state::build` 扫描一行，`scan_run_end` 按以下边界分段：

- image
- composition
- builtin Box Drawing
- font style
- alpha
- blink
- color emoji 在后续阶段成为单独运行

`append_run_text` 在同一个 cell 遍历中追加 UTF-16 文本和 cell map。`run` 保存：

- `start` / `end`：行内列范围
- `text_offset` / `text_length`：run 在 flat text arena 中的范围
- color spans
- cell_span_begin / cell_span_count：run 在 cell arena 中的范围
- foreground、alpha、style、blink、color 标志

### glyph 定位

`text_engine::run_renderer::DrawGlyphRun` 接收 `DWRITE_GLYPH_RUN` 和
`DWRITE_GLYPH_RUN_DESCRIPTION`。当前实现按以下顺序工作：

- 有 cell map 时，回调不会立刻 rasterize；它复制 glyph run 数据，使用 cell map 和
  `clusterMap` 建立 glyph unit、group 和每个 cell 的 DWrite `bidiLevel`。
- 所有 glyph run 回调完成后，按 cell 的 bidi level 进行 UBA L2 反转，得到视觉 cell
  列；它由 DWrite 已完成的全局 Bidi 决定，而不是各 callback 局部决定。
- 在 group 对齐之前，按决策 10 计算每个 glyph run 的整体 scale：
  - 包含 split cell 的 run 不缩放；
  - 否则取所有 group 的 `cell_width / group_natural_advance` 最小值；
  - 若小于 1，缩放该 run 的 `fontEmSize`、advances 和 offsets，并按统一比例更新每个
    group 的自然视觉左边缘。
- 对每个未 split 的 group，以视觉最小 cell 列为锚点，使用缩放后的自然视觉左边缘计算
  平移量，只调整该 group 的 `DWRITE_GLYPH_OFFSET.advanceOffset`。
- 调整后每个 DWrite glyph run 仍然只做一次 glyph rasterization，生成一个 atlas
  region。

`glyph_bitmap.left` 仍是 ink bounds 相对 run 原点的偏移；`renderer_grid_painter` 仍用：

```cpp
x = start * cell_width + region.left;
```

定位基准已经由每个 group 自己的 cell 决定；group 之间不通过 DWrite 累计 advance 相连。

### 形状和缓存

- `rasterize` 用 `IDWriteTextLayout` 做完整 paragraph shaping。
- `drawing_effect` 范围用于前景色，不拆文本；DWrite 可能在 effect/style/word 边界拆
  glyph run，因此 group 不跨 DWrite glyph run。
- 每个 complex run 仍对应一个或多个 atlas region；region 不携带 source cell。
- `renderer_row_shaped_cache` 的 key 包含 row、style、text、color spans 和 cell map。
- `renderer_glyph_cache` 的 row/transient 路径以及 color cache 都接收 cell map；color
  cache key 也包含 cell map。
- 为了在所有 callback 完成后才知道全局 Bidi 顺序，text engine 在本次 shaping 调用
  内暂存 glyph run 数据。它是 transient scratch，不属于 row cache 或跨帧状态。

### 可以直接利用的信息

1. `renderer_complex_run_state::append_run_text` 已经在 O(cell) 遍历中拿到每个 cell
   的文本和列号。
2. DWrite `DWRITE_GLYPH_RUN_DESCRIPTION` 提供 clusterMap、textPosition、stringLength。
3. `DWRITE_GLYPH_RUN` 已经包含 visual glyph order、glyph advances、glyph offsets 和
   bidiLevel。
4. `IDWriteTextLayout` 已经在完整 run 上完成 shaping；不需要重新 measure 或重新 shape。
5. `glyph_bitmap` / `atlas_region` 已经承载一次 rasterization 结果；不需要新增
   per-glyph 的 atlas 条目或每帧重排。

### DWrite 直接 probe 的结论

以下结论来自直接使用 DWrite，不参考任何终端实现。测试文本为
`السلام عليكم 123 English`，字体 Segoe UI，16 DIP。

- Arabic run 的 `bidiLevel` 为 1，`baselineX = 113.47`，glyph advances 全部为正，
  总和为 87.58。它从右端 origin 向左推进，因此整个 run 的视觉左边缘是
  `113.47 - 87.58 = 25.89`。
- LTR run 的 `bidiLevel` 为偶数，`baselineX` 就是视觉左端，位置从左向右累加。
- `DWRITE_GLYPH_RUN_DESCRIPTION.clusterMap` 的长度是 `stringLength`，按文本位置
  索引；值是该位置所属 glyph cluster 的**首个 glyph index**。简单一字一 glyph 时为
  `0,1,2,...`；多 cluster 共享 glyph 或多 glyph 共享 cluster 时会出现重复/跳变。
- Arabic 词边界可能被 DWrite 拆成多个 glyph run；不能假设一个 glyph run 覆盖一个词或
  整个 segment。group 不跨 DWrite glyph run，但全局视觉 cell 顺序必须在所有 callback
  完成后计算。
- `DWRITE_GLYPH_OFFSET.advanceOffset` 的正方向随 run 方向变化：LTR 正数向右移动，
  RTL 正数向左移动。

参考 DWrite 接口说明：

- [DWRITE_GLYPH_RUN_DESCRIPTION](https://learn.microsoft.com/en-us/windows/win32/api/dwrite/ns-dwrite-dwrite_glyph_run_description)
- [DWRITE_GLYPH_RUN](https://learn.microsoft.com/en-us/windows/win32/api/dwrite/ns-dwrite-dwrite_glyph_run)
- [DWRITE_GLYPH_OFFSET](https://learn.microsoft.com/en-us/windows/win32/api/dwrite/ns-dwrite-dwrite_glyph_offset)

### 验证代码和结果

验证只使用 DWrite 的 `IDWriteTextLayout::Draw` 和自定义
`IDWriteTextRenderer::DrawGlyphRun`，不调用终端渲染代码。核心代码：

```cpp
HRESULT DrawGlyphRun(..., FLOAT baseline_x, ..., const DWRITE_GLYPH_RUN *run,
                     const DWRITE_GLYPH_RUN_DESCRIPTION *desc, ...) noexcept override
{
    std::printf("baseline=%.2f glyphs=%u bidi=%u textPos=%u strLen=%u clusterMap=",
                baseline_x, run->glyphCount, run->bidiLevel,
                desc->textPosition, desc->stringLength);
    for (UINT32 i = 0; i < desc->stringLength; ++i)
        std::printf("%u,", desc->clusterMap[i]);
    // 同时打印 glyphAdvances/glyphOffsets
    return S_OK;
}

// 测试文本: "السلام عليكم 123 English"
factory->CreateTextLayout(text, length, format, 100000.0f, 1000.0f, &layout);
layout->Draw(nullptr, &probe_renderer, 0.0f, 0.0f);
```

实测结果摘要：

```text
Arabic run:
  baseline=113.47, glyphs=13, bidi=1, textPos=0, strLen=13
  clusterMap=0,1,2,3,4,5,6,7,8,9,10,11,12
  sum(advances)=87.58  ->  visual left = 113.47 - 87.58 = 25.89
LTR digits run:
  baseline=0.00, bidi=0, textPos=13, strLen=3, clusterMap=0,1,2
  advances positive from left
LTR English run:
  baseline=117.85, bidi=0, textPos=17, strLen=7, clusterMap=0,1,2,3,4,5,6
```

结果说明：`clusterMap` 的长度是 `stringLength`，按文本位置索引且值是 cluster 的首个
glyph index；Arabic run 的 baseline 在右侧且 advances 仍为正，因此视觉左边缘必须
按 RTL 方向扣减 advances。该验证证明 DWrite 元数据语义；网格实现效果由
`test_text_metrics` 的宽 cell 单 glyph、RTL 双词和人工视觉检查覆盖。

## 设计

### 1. 在已有扫描中建立 cell map

在 `append_run_text` 现有的 cell 循环里，为每个非 continuation cell 追加一条
`text_cell_span`：

```cpp
struct text_cell_span
{
    std::uint32_t text_offset;   // 相对 run text 起点
    std::uint16_t column;        // 相对 run.start 的列号
    std::uint8_t text_length;    // 该 cluster 的 UTF-16 长度；来自 cell extent
    std::uint8_t flags;          // bits 0..1 column_width, bit 2 complex, bit 3 whitespace
};

static_assert(sizeof(text_cell_span) == 8);
```

- `column` 使用现有 `interop::column_count`（16 bit）宽度。
- `text_length` 不超过现有 cell extent 的 8 bit 长度；写入时断言。
- `column_width`（1 或 2）、`complex`、`whitespace` 压缩在一个 byte 中，剩余 bit
  断言为零。
- `text_offset` 保留为 32 bit，避免 text engine 为了给每个 glyph/group 查找 cell
  再做一次 prefix-sum 或额外扫描；这是用 4 byte/cell 换 O(1) 查找的明确取舍。
- 这个结构体没有 padding，每 cell 8 byte；只对需要 shaping 的 run 建立。

`run` 增加 `cell_span_begin` / `cell_span_count`，arena 归
`renderer_complex_run_state` 所有。每条记录在 append 文本时顺便写入，不新增第二次
cell 扫描。

注意：

- `text_offset` 是该 cluster 在 run 文本中的起点；continuation 不写入。
- 宽 cell 的 `column_width` 为 2；下一个 cluster 的列号按 cell 的实际宽度递增。
- `complex` 使用已有 `is_complex_cell`，不引入脚本特判。
- `whitespace` 使用现有空白判断；它既让文本被 shape，又成为定位组的边界。
- color spans 仍按现有方式保存；cell map 不能依赖 color span，因为颜色一致时
  color span 可能为空。

### 2. glyph unit 到 cell 的映射

`run_renderer::DrawGlyphRun` 保留 `DWRITE_GLYPH_RUN_DESCRIPTION`，用已有 cell map
和 DWrite clusterMap 建立 glyph unit，不反转整段字符串：

1. 用 `description.textPosition` / `description.stringLength` 找到当前 glyph run
   覆盖的 cell 子区间；cell map 按 `text_offset` 有序，因此只需二分定位起点，再遍历
   该 glyph run 覆盖的 cell。
2. 对每个 cell，读取：

   ```text
   glyphStart = clusterMap[cell.text_offset - description.textPosition]
   ```

   `clusterMap` 按文本位置索引，值是该 cluster 的首个 glyph index。一个 cell 的
   cluster 起始位置已经对应 cluster 起点，不需要扫描 cell 内的每个 UTF-16 unit。
3. 把所有 cell 的 `glyphStart` 标记为 cluster 起点，建立 `nextStart[g]`：在 glyph
   index 序列上找到下一个 cluster 起点（没有则 `glyphCount`）。这样得到 cell 所属
   glyph unit 的区间 `[glyphStart, nextStart[glyphStart])`：
   - 一个 cell 有多个 glyph：区间包含同一 unit 的所有 glyph；
   - 一个 glyph 跨多个 cell：这些 cell 的 `glyphStart` 相同，cell 范围是连续多列；
   - 一个 cell 内的多个 DWrite glyph cluster（如 mark 拆分）包含在该 cell 的区间内，
     不需要逐个建立 cell。
4. 按 cell 的文本顺序合并相同 `glyphStart` 的 cell，得到一个 unit：记录
   `glyphBegin/glyphEnd`、`min_col/max_col`、complex/whitespace。cell 顺序与 run
   文本顺序一致；RTL 的视觉方向由 glyph run 的 `bidiLevel` 处理，不改变 cell 的
   逻辑顺序。
5. 如果 `clusterMap` 为空，DWrite 表示该 run 没有 cluster 重排；此时只接受已经验证
   的简单 run（`glyphCount == cell 数`、每 cell 一个 glyph），按 glyph index 顺序
   和 cell 顺序一一映射，并使用断言。复杂 run/无法验证的 run 不允许走这个分支。
6. 一个 cell 的文本范围如果跨过 callback 边界，或同一 cell 被多个 callback 覆盖，
   标记该 cell 为 split；其 glyph 不参与网格平移，包含它的 group 在最终 adjust 时
   跳过。`glyphStart` 无效、区间无法覆盖 glyph 数组、或 unit 的 cell 范围不连续时，
   使用断言，不增加恢复路径。
7. 每个 callback 的 `bidiLevel` 记录到它覆盖的每一个 cell。所有 callback 完成后，
   用这些 cell level 做全局 UBA L2 重排，得到视觉 cell 列；group 的最终锚点来自这个
   全局结果，而不能在单个 callback 内局部决定。

这里只遍历当前 glyph run 覆盖的 cell 和 glyph；不需要扫描完整 run 字符串，也不需要
再次遍历 screen cells。cell map 已经在 `append_run_text` 的已有 cell 遍历中产生，
因此新增工作不形成独立的 row analysis 阶段。由于视觉锚点依赖所有 callback 的 bidi
level，text engine 必须在本次 layout Draw 中暂存 glyph run 数据，等所有 callback
结束后再统一调整和 rasterize。

### 3. positioning group 规则

先按上面得到的 cluster/glyph unit，再把 unit 合并为 positioning group。unit/group
按 cell 的文本顺序遍历；RTL 的视觉方向由 glyph run 的 `bidiLevel` 处理，不改变
cell 的逻辑顺序。邻接检查按列号绝对邻接进行。

| 情况 | 处理 |
|---|---|
| 一个 cluster → 一个 glyph，且 cell 是简单 cell | 单独一个 group，锚到该 cell |
| 一个 cluster → 多个 glyph（mark/组合） | 这些 glyph 是一个 unit；整体一个 group |
| 多个 cluster → 一个 glyph（ligature） | 一个 glyph/unit；覆盖多个 cell，锚到视觉最小列 |
| 多个相邻 complex cell → 连续 glyph | 同一 DWrite glyph run 内、两个 unit 的 cell 范围紧邻、没有非 complex unit 插在中间时合并 |
| 空白 cell | 结束当前 group；空白本身不产生定位 glyph |
| 简单 Latin/digit 等连续 glyph | 每个 glyph 单独 group；不被词级 DWrite run 合并 |
| DWrite glyph run 边界 | 结束当前 group，不跨 run 合并 |
| 字体/style/bidi 变化 | 结束当前 group；这是已确认的运行边界策略 |

邻接判断使用 unit 的 `[min_col, max_col]`：

```text
相邻 = a.max_col + 1 == b.min_col || b.max_col + 1 == a.min_col
```

这样不需要扫描中间的空格或文本。若中间隔着空白/simple cell，列范围不邻接，group
自然结束。复杂 unit 只有在列范围相邻时才合并；多 cell ligature 的列范围包含所有
占用 cell。

“连写序列”的合并仅针对 complex cell；这个限制保证第一项需求仍然成立：一个简单
cluster 对应一个 glyph 时，它最终仍然对齐到自己的 cell。DWrite 可能在词边界拆出
多个 glyph run；视觉顺序必须由所有 callback 的 cell bidi level 统一决定，不能把
单个 DWrite run 当作完整 RTL 序列。

一个跨多个 cell 的 glyph 之后的相邻 complex unit 可以继续合并到同一 group（决策
7）；只有 group 之后的下一组才重新以自己的 cell 为锚点。这样不会为了给每个 glyph
单独设锚点而切断连写，也减少了额外条件判断。

### 3.1 生成 group 的伪代码

以下步骤在每个 glyph run callback 内构建 group；group 的目标视觉列在全部 callback
完成后由 cell-level Bidi 计算，不在 callback 内决定：

```text
find cell range covering [textPosition, textPosition + stringLength)

for each cell in that range:
    g = clusterMap[cell.text_offset - textPosition]
    start[g] = true
    cellGlyphStart[cell] = g

build nextStart[] from start[] over glyph indices:
  next = glyphCount
  for g from glyphCount-1 down to 0:
      if start[g]: nextStart[g] = next; next = g

build units in cell text order:
  current unit = none
  for each cell:
      g = cellGlyphStart[cell]
      if current exists and current.glyphStart == g:
          extend current cell range
      else:
          finish current unit
          start unit { glyphStart=g, cells=[cell] }
  finish current unit

for each unit:
  unit.glyphEnd = nextStart[unit.glyphStart]
  unit.complex = any source cell is complex
  unit.whitespace = all source cells are whitespace

groups:
  for each unit in cell order:
      if unit.whitespace:
          finish current group
      else if unit.complex && current group exists && adjacent(current.cells, unit.cells):
          extend current group
      else:
          finish current group
          start new group with unit
  finish current group

for each glyph run callback:
  assign run.bidiLevel to every cell in its cell window

after all callbacks:
  compute visual cell columns by UBA L2 over the cell levels and widths

for each group:
  anchor_column = min(visual cell column of every cell covered by the group)
  natural_left = min(visual_advance_box_left(g) for g in group)
  delta = anchor_column * cell_advance - natural_left
  for g in group:
      glyphOffsets[g].advanceOffset += (bidiLevel & 1) ? -delta : delta
```

`nextStart` 只遍历 glyph index 一次；cell 只遍历当前 glyph run 覆盖的子区间。单元
合并和 group 合并都是同一遍 cell 遍历，不读取 row/string 第二遍。断言保证每个 glyph
都落在某个 unit 的 `[glyphStart, glyphEnd)` 区间内，且 unit 的 cell 范围连续。

### 4. 目标位置

对 positioning group：

```text
anchor_column = min(visual_cell_column[cell] for every cell covered by the group)
target_x      = anchor_column * cell_advance
```

`visual_cell_column` 来自所有 DWrite glyph run 完成后按 `bidiLevel` 进行的 UBA L2
反转；它确保 RTL 词、数字、LTR 嵌入段的视觉顺序与 DWrite 一致。组内 glyph 的相对
位置不变；组与组之间只通过各自的视觉 cell 锚点定位。

### 4.1 实现步骤

1. 初始化每个 cell 的 DWrite bidi level；每个 glyph run callback 把它覆盖的 cell
   标记为已见并记录 level。一个 cell 被多个 callback 覆盖时必须断言 bidi level 相同，
   把它标记为 split；每个 cell 最终必须被覆盖。
2. 从最大 level 到最低奇数 level，对 level 不低于当前值的连续 cell 序列反转。正文
   段落是 LTR，因此最低奇数 level 为 1；没有奇数 level 时不做反转。
3. 按反转后的 cell 顺序，以 cell 的 `column_width` 累加得到每个逻辑 cell 的视觉列。
4. group 的视觉列是它覆盖的 cell 的最小视觉列。
5. 这一步只处理 cell，不处理 glyph 内部形状；glyph 的相对几何仍由 DWrite 决定。

坐标是 run-local 坐标，即 `run.start` 记为 0。最终 quad 仍由 painter 加上：

```text
run.start * cell_advance
```

这样缓存中的 shaped atlas 结果可以跨行复用；`run.start` 不进入 cache key。

对于前导数字、括号、空格等：

- 空白 cell 不产生定位 group；它仍占用视觉 cell 列，供其他 group 计算锚点。
- 数字和简单 LTR glyph 各自锚到自己的视觉 cell 列。
- complex 连写组锚到其占用 cell 的视觉最小列。
- 后面的 group 仍按自己的 `anchor_column` 定位，不读取前一个 group 的 advance 或 delta。

### 4.2 glyph run 整体缩放

这一步在决策 10 确认后加入；先于 group 平移执行，不重新 shaping。

对每个 DWrite glyph run：

```text
if any cell covered by this run is split:
    scale = 1
else:
    scale = 1
    for each group in this run:
        if group_natural_advance <= 0:
            continue
        scale = min(scale, group_cell_width / group_natural_advance)
```

`group_natural_advance` 是该 group 覆盖的 glyph 的 advance 之和，不是 ink bounds；
`group_cell_width` 是该 group 覆盖的 cell 的 `column_width` 之和乘以 `cell_advance`。
一个 run 内所有 group 共用一个 scale，取最小值，所以某个 group 会因同 run 其他 group
而缩小。scale 只允许 `<= 1`，不会放大原本小于 cell 的 run。

若 `scale < 1`：

```text
run.fontEmSize *= scale
for glyph in run:
    glyph.advances[glyph] *= scale
    glyph.offsets[glyph].advanceOffset *= scale
    glyph.offsets[glyph].ascenderOffset *= scale
for group in run:
    group.natural_left =
        baseline_x + (group.natural_left - baseline_x) * scale
```

最后一行利用所有横向 advances/offsets 都按同一比例缩放，避免重新扫描 glyph；之后再
按 §5 的公式计算 `delta` 并写入 alignment offset。缩放不改变 glyph indices，因此
ligature、mark 和连写关系保留；因为使用统一比例，质量上只改变绝对大小，不改变相对
几何。

### 5. 用 glyph offset 调整位置，而不是重新 shape 或拆 atlas

每个 glyph run 的自然视觉位置按 DWrite 的坐标约定计算。设：

- `baseline_x` 为 `DrawGlyphRun` 传入的 run origin；
- glyph 数组为 DWrite 的 visual 顺序；
- `advance_i` 为 `glyphAdvances[i]`；
- `offset_i` 为 `glyphOffsets[i].advanceOffset`；
- 对 RTL（odd `bidiLevel`），glyph 从右向左推进。

先计算每个 glyph 的视觉 advance-box 左边界。这里使用的是当前阶段的
advances/offsets：如果该 run 触发了 §4.2 整体缩放，已经是缩放后的值；否则是 DWrite
原始值。

```text
LTR:
  left_i = baseline_x + sum(advance_j, j < i) + offset_i
RTL:
  left_i = baseline_x - sum(advance_j, j <= i) - offset_i
```

一个 group 的自然左边缘为组内 `left_i` 的最小值。目标位置为 group 的
`target_x`，所以：

```text
delta = target_x - group_natural_left
```

然后：

- 对 group 内每个 glyph，按 run 方向把视觉位移写成 `advanceOffset`：
  - LTR：`advanceOffset += delta`
  - RTL：`advanceOffset -= delta`
- 网格平移阶段不改 glyph indices、文本或 glyph advances；只有 §4.2 的整体缩放阶段会
  按统一 scale 写入 advances 和 offsets。
- 实现必须先在当前阶段（原始或整体缩放后）的 advances/offsets 上计算所有 group 的
  `natural_left` 和 `delta`，再写入对齐用的 offset；不能边修改边计算后续 group。
- 如果原始 `glyphOffsets` 为空，为整个 glyph run 创建零初始化的 offset scratch 数组；
  如果已有，复制后再修改。`glyphAdvances` 为空时是内部约定破坏，使用断言。
- 使用调整后的 `DWRITE_GLYPH_RUN` 调用一次现有
  `CreateGlyphRunAnalysis` / `TranslateColorGlyphRun`。
- 仍然只产生一个 glyph run 的 atlas region。

`group_natural_left` 必须使用当前阶段（整体缩放后、组平移前）的 positions 计算；所有组
从同一份 advances/offsets 推导。网格平移只修改 offset，不修改 advance；因此前一个
group 的 delta 不会改变后一个 group 的自然推进位置。整体缩放只在整个 run 上执行一次
并发生在组平移之前。

组内所有 glyph 加同样的视觉 delta，因此：

- ligature 不会拆开。
- base + mark 不会错位。
- Arabic 连写序列内部的 glyph 相对位置不变。
- 下一组独立计算自己的 delta；前一组的 delta 不累加到下一组。
- glyph 的 bearing、ink 越界行为保持字体原样；整体缩放时 ink 也按同一比例缩小。
- 网格平移只改变横向位置；`baseline_y`、ascent、行高和 scroll 偏移不变。整体缩放会
  改变 `top`/ink 高度，但不改变 baseline 或行高。

这一公式已经与直接 DWrite probe 对照：Arabic run 在 `bidiLevel=1` 时
`baselineX=113.47`，advances 总和为 87.58，视觉左边缘为 `25.89`；LTR run 的
`baselineX` 是左端。实现使用断言和 RTL 双词测试约束公式与实际
`CreateGlyphRunAnalysis` 的输出一致。

### 6. color、composition 和 transient fallback

- 单色路径和 color glyph 路径都使用同一个调整后的 glyph run；color 的
  `TranslateColorGlyphRun` 使用调整后的 offsets。
- color emoji 如果有自己的 run 分组，使用同一 group 规则和 anchor 规则。
- `renderer_glyph_cache` 的 row/transient 两个入口都要接收 cell map；否则 atlas
  allocation 失败后的 fallback 会回到旧的累计推进定位。
- composition 若走单独的 run，也可以按 composition cells 构造 cell map；如果暂不
  扩展，需要在文档/断言中标明其不在本方案覆盖范围内，不能静默沿用错误位置。
- color spans 变化仍可能改变 DWrite 拆分出的 glyph run；group 不跨 run。这是已确认
  边界的直接后果。

### 7. 断言和诊断

内部约定使用断言，不增加 Release fallback：

- cell map 覆盖所有需要定位的 cluster。
- glyph 的 source text position 能映射到 cell。
- 每个 glyph 恰好属于一个 group。
- group 至少有一个 glyph，anchor 是该 group 的 source cell 的视觉列。
- 每个 cell 的 bidi level 都被覆盖；一个 cell 被两个 glyph run 以不同 level 覆盖时断言。
- 每个 cell 的文本范围被覆盖；跨 glyph run 的 cell 标记为 split，其 group 不调整。
- target x 在 run-local 的合理范围；超出 glyph ink 范围是允许的，但必须来自明确计算。
- DWrite 返回的 clusterMap、glyphCount、stringLength 与 cell map 一致。
- bidi 方向与目标锚点的 probe 测试通过。

### 8. 所有权与调用链

```text
renderer_row_cache / screen cells
  -> renderer_complex_run_state::build
       cell map owns text offset -> column + complex/whitespace
       run owns { text, color spans, cell map range }
  -> renderer_grid_painter
       passes borrowed cell map to glyph cache
  -> renderer_glyph_cache / cell_atlas / color_cell_atlas
       passes borrowed cell map to text_engine::rasterize / rasterize_color
  -> run_renderer::DrawGlyphRun
       copies glyph run data and bidi levels into transient pending runs
       builds groups from DWrite glyph run + description
  -> after all callbacks: UBA L2 visual cell columns, adjust offsets, rasterize
  -> glyph_bitmap / atlas_region
       returned bitmap is already grid-aligned relative to run origin
  -> painter
       adds run.start * cell_advance
```

- cell map 由 `renderer_complex_run_state` 创建和持有，text engine、glyph cache 只借用，
  不复制成第二个长期状态。
- row-shaped cache 和 color cache 需要把它作为 key 的一部分复制到 cache arena；这是
  唯一的持久副本。
- pending glyph run、glyph copies、group、自然位置、delta 和 bidi 临时数组只存在于
  `rasterize` / `rasterize_color` 的同步调用期间，调用结束后释放引用。
- text engine 不读取 `screen::cell`，也不重新扫描行；它只接收已有信息。
- `IDWriteGlyphRunAnalysis` 和 color translation 仍由现有设施执行；本方案不引入新的
  DWrite layout 或重新 shaping。

### 9. 接口草案

以下是当前接口；类型沿用 `interop` 和现有 arena 风格。

```cpp
// renderer_complex_run_state
struct run
{
    // existing fields ...
    interop::element_count cell_span_begin{};
    interop::element_count cell_span_count{};
};

std::span<const uitext::text_cell_span> cells_of(const run &value) const noexcept;

// renderer_grid_painter / renderer_glyph_cache / cell_atlas
bool find_row_runs(std::u16string_view text,
                   uitext::font_style style,
                   std::vector<uitext::atlas_region> &out,
                   std::span<const uitext::text_color_span> colors,
                   std::span<const uitext::text_cell_span> cells);

// text_engine
void rasterize(std::u16string_view text,
               std::vector<glyph_bitmap> &out,
               font_style style,
               std::span<const text_color_span> colors,
               std::span<const text_cell_span> cells);

void rasterize_color(std::u16string_view text,
                     std::vector<color_glyph_bitmap> &out,
                     std::span<const text_color_span> colors,
                     std::uint32_t foreground,
                     std::span<const text_cell_span> cells);
```

- `text_cell_span::column` 是相对 run start 的逻辑列号；定位前还要按 cell bidi level
  得到视觉列。
- text engine 使用自身已有的 `metrics().advance` 作为 `cell_advance`，不读取配置或
  screen cell。调用方与 text engine 的 advance 不一致时使用断言。
- `renderer_row_shaped_cache::find_or_insert` 的 key 增加 `std::span<const text_cell_span>`。
  cache 比较按字段进行（或按显式构造的无 padding hash），不能对结构体做 raw memcmp。
- `renderer_glyph_cache::find_transient_runs` 也增加相同的 cell span 参数，保证
  row cache 失败后的 transient 路径定位一致。
- `color_cell_atlas::find_or_add` 和 `renderer_glyph_cache::find_color` 也包含 cell map；
  color cache key 包含 cell map。
- `cell_atlas` / `color_cell_atlas` 只把 cell map 转交给 text engine；它们不需要理解
  列号或 grouping 规则。

### 10. 内存与状态

新增的持久状态只有：

| 状态 | 大小 | 生命周期 |
|---|---:|---|
| `text_cell_span` | 8 byte / 非 continuation cell | 仅 shaped run；由 run state arena 持有 |
| `run.cell_span_begin/count` | 8 byte / run | 同上 |
| row-shaped cache 的 cell span 副本 | 同 `text_cell_span` | 与 shaped cache entry 同生命周期；entry 淘汰时回收 |
| color cache key 的 cell span 副本 | 同 `text_cell_span` | 与 color cache key 同生命周期；随 cache 重置回收 |

不新增：

- `glyph_bitmap` 字段。
- `atlas_region` 字段。
- 每个 glyph 的定位元数据或 `DWRITE_GLYPH_OFFSET` 长期存储。
- 每个 group 的持久 cache。
- 第二个 `text_cell_span` arena 或第二套 row/cell cache。
- 额外的 `line`/`row` 对齐状态。

group、自然位置、delta、cell bidi level、视觉列、split flag、glyph offsets/advances
以及 pending glyph run 都是 text engine 调用期间的临时数据，使用可复用 vector；
不作为 cache 或跨帧状态保存。pending glyph run 复制 glyph 数据是为了在所有 DWrite callback 完成后
才知道全局 Bidi 顺序；它不是 per-glyph 持久状态。简单 run 不进入 shaping 路径，不产生
cell map。

`pending_glyph_run` 的 glyph indices/advances/offsets 是当前 shaped glyph run 的
临时副本；每个 glyph run 在调用结束时清除。尚未压缩成 flat arena，原因是 DWrite
callback 的 glyph run 数量和 glyph 数量都取决于本次 layout；此副本不进入 atlas，
也不参与下一帧缓存。

设计上避免把可推导状态重复保存：

- `run.start/end` 是现有布局边界，cell map 的 column 是相对 `run.start` 的定位信息；
  两者用途不同，保留。
- 不在 cache 里保存 group、delta 或自然左边缘；它们可以由 text、style、color spans、
  cell map 和 DWrite glyph run 重新推导，而 row-shaped cache 保存最终 atlas regions。
- `text_cell_span.text_offset` 是唯一有意保留的“可推导”字段，用于避免额外的
  prefix-sum 扫描和随机查找。若后续测量证明内存比查找成本更重要，可以改成仅存
  `text_length` 并在 cell 遍历中维护累计 offset；这不需要改 group 语义。
- `column_width` 不单独存 32 bit：宽 cell 只需 2 bit；`complex/whitespace` 各 1 bit。

## 性能分析

现有复杂文本路径已经必须完成：

- 遍历 cell 构造 run 文本。
- DWrite layout shaping。
- 遍历 glyph run 并生成 alpha texture。
- 将结果存入 row-shaped atlas。

本方案新增工作：

- 在已有的 cell 循环中多写一条 `text_cell_span`：O(C)，不新增一次扫描。
- 在已有的 `DrawGlyphRun` 回调中，按 glyph run 的 text range 定位并遍历其覆盖的
  cell 子区间：总计 O(C + G) 的线性映射；每个 cell 只读一次 `clusterMap` 的对应项，
  `nextStart` 只扫描 glyph indices 一次。不反转整段字符串，不扫描 cell 内部的 UTF-16
  unit。只有原本就进入 shaping 路径的 run 才会付出这项成本；普通 scalar/safe run
  仍走原来的 per-cell glyph 路径。
- 有 cell map 时，把当前 glyph run 的 indices/advances/offsets 复制到 pending scratch：
  O(G) 时间/临时内存。复制一次是为了等所有 callback 完成后计算全局视觉 cell 顺序，
  避免第二次 layout Draw 或重新 shaping。
- 每个 cell 登记 bidi level，并在所有 callback 后做 UBA L2 cell 重排：O(C * L)，L 为
  DWrite result 中的最大 bidi level；再按 cell 宽度累加视觉列。没有按自然 x 排序
  glyph/group，因此不引入 O(G log G) 排序。
- 每 group 计算一次 delta 并修改 pending offsets：O(G)。
- 每个 pending glyph run 仍只调用一次 glyph run analysis，仍只生成一个 atlas region。

不增加：

- 不增加第二遍 row/string 扫描，也不调用第二次 `IDWriteTextLayout::Draw`。
- 不按 cell 重新 shape 文本（会破坏 Arabic 连写）。
- 不按自然 x 排序 glyph/group。
- 不为每个 glyph 单独创建 `IDWriteGlyphRunAnalysis`。
- 不新增 per-glyph atlas entry 或 per-glyph texture upload。
- 不重新做 hit test、字符测量或字体回退探测。
- 不引入 Unicode Joining_Type 表或脚本分支。

因此相对当前路径，复杂度仍由 shaping 和 glyph rasterization 主导；新增成本是线性
小常数，并且全部落在已有的遍历中。

## 被否决的方案

### 按 cell 分别 shape

会切断 Arabic 连写、bidi 和 kerning，不符合“多个 cluster 一个 glyph 不拆开”。

### 每个 glyph 单独 rasterization

可以简化定位，但会对每个 glyph 创建 glyph run analysis，显著增加 CPU/GPU/atlas
开销；也与“高性能、避免新增 O(N) 分析”的目标冲突。

### 用前一个 glyph 的 advance 计算下一个位置

这是当前问题的来源。下一个 glyph 必须从自己的 cell 映射得到位置，不能从前一个
glyph 的宽或 delta 推导。

### 用 `SetDrawingEffect` 解决定位

drawing effect 只解决前景色传递，不提供网格锚点，也不能改变 glyph advance/offset。

### 用 glyph ink bounds 对齐 cell

字体 ink 可以超出 advance box；用 ink bounds 对齐会破坏 bearing、连写和溢出语义。
本方案按 advance/run origin 定位，保留像素溢出能力。

## 测试计划

### 单元/CLI 测试

1. 单 cluster 单 glyph 位于第 10 列：定位原点到 `10 * cell_advance`。
2. 多个连续 complex cluster 的 Arabic 连写序列：只产生一个 group；内部相对位置不变。
3. lam-alef 等一个 glyph 覆盖多个 cluster：glyph 不拆开；锚点为视觉最小列；相邻 complex
   仍按连写规则合并，组结束后的 glyph 使用自己的 cell。
4. 一个 cluster 多个 glyph（base + mark）：group 不被拆开。
5. LTR simple glyph 与 RTL complex group 相邻：各自独立锚定。
6. 空白、barrier、style/font/bidi run 边界分别结束 group。
7. RTL odd bidi level：验证视觉方向归一化后的 anchor，而非错误地使用左侧累计。
8. 两个 RTL 词的视觉顺序正确，且视觉 cell 顺序由所有 callback 的 bidi level 统一决定。
9. 宽 cell/continuation：文本偏移和列号映射正确。
10. 前导空格、前导数字、前后 LTR 字符不影响后续 glyph 锚点。
11. 同一个 text、不同 cell map：row-shaped cache 和 color cache 必须 miss。
12. atlas fail/transient fallback 与 row cache 结果位置一致。
13. 纵向 baseline 和滚动偏移不变。
14. 一个 glyph run 的自然 advance 超过 cell 宽度时：整个 run 按 advance 等比缩放；
    glyph 尺寸缩小，后续 run 仍按自己的 cell 定位，且不再重叠。
15. 包含 split cell 的 run 不缩放；其他 run 的缩放不受影响。

### 视觉验证

- `sample.txt` 的制表符框不受影响。
- Arabic/Urdu 选择、颜色变化时，连写组不因逐 glyph 平移而断开。
- 一个 glyph 的 ink 超出其 cell 时不被裁切。
- 前后有数字/LTR 文本时，后续 glyph 仍落在自己的列。

### 当前验证状态

- Release 和 Debug+ASAN 的 `test_text_metrics` 均通过。新增断言覆盖：
  - 宽 cell 后单 glyph 的 cell 对齐；
  - Arabic 两个词的 RTL 视觉顺序；
  - group 完整性（alignment 前后 glyph region 宽度误差不超过栅格化取整）；
  - color cache key 的 cell map 以及 color glyph 的 cell 对齐路径；
  - ZWJ 颜色序列在单 cell 被 DWrite 拆分时的自然定位路径；
  - Tamil glyph run advance 超过 cell 宽度时整体等比缩放、后续 `Cor` run 不缩小且
    两个 region 不再重叠。
- `sample.txt` 的制表符框绘制保持正常，未受横向 glyph 对齐影响。
- Arabic/Urdu 多行人工检查：词序正确，组内连写未因对齐而拆开；数字、Latin、空格
  前后不会推动后续 group。
- 纵向 baseline、ascent 和滚动偏移未修改；整体缩放只改变 glyph ink 的绝对大小。

## 验收标准

当前实现必须同时满足：

1. 一个简单 cluster/一个 glyph 位于任意视觉列 `c` 时，其定位左边缘等于
   `c * cell_advance`，不随前一个 glyph 的 advance 或 delta 改变。
2. 一个 complex 连写序列在任何列起点下保持组内 glyph 相对位置不变；组内不拆开。
3. 一个 glyph 覆盖多个 cluster 时只作为一个 unit；它后面的相邻 complex unit 按连写
   规则合并，group 结束后下一个 glyph 以自己的 cell 定位。
4. 空白、barrier、字体/style/bidi/glyph-run 边界不会把不同 group 错连。
5. 前后有空格、数字、Latin 或其他 group 时，目标 group 的 cell 对齐不漂移。
6. 宽 cell/continuation 的列号与文本偏移映射正确。
7. 不增加新的 row/cell/string 第二次分析阶段；只在已有 run 构造、shape、glyph
   rasterization 中增加线性小常数工作。
8. 不引入 per-glyph DWrite analysis、per-glyph atlas entry、重新 measure 或
   Unicode joining 表。
9. 网格平移不改变 glyph 尺寸；决策 10 的整体缩放按 advance 比例改变 glyph ink 的
   宽度和高度，但 `baseline_y`、ascent、行高、scroll 偏移和 ink clip 不变。
10. 内部不变量失败时断言；Release 不保留自动修正路径。
11. 一个 group 的自然 advance 超过 cell 宽度时，所属 glyph run 的所有 group 使用同一个
    最小 scale；缩放后每个未 split group 的目标位置仍正确，split run 不缩放。

## 未决/限制

- style/font/bidi/color effect 造成的 DWrite glyph run 边界是否会切断 Arabic 连写，
  是已确认策略的已知限制；如果实际视觉验证发现不可接受，需要另行决定是否允许跨
  这些边界合并 group。
- `clusterMap` 已由 DWrite probe 确认按文本位置索引，值是 cluster 的首个 glyph
  index。实现要求 `clusterMap` 非空；为空时只接受已断言的简单 run，不接受复杂 run。
- 一个 cluster 的 glyphs 如果被 DWrite 拆到多个 glyph run，不能跨 run 合并；
  group 边界与已确认的运行边界策略一致。
- 一个 split cell 所属的 positioning group 整体不调整；因此如果该 group 还覆盖相邻
  cell，相邻 cell 也保留 DWrite 自然定位。这是避免把同一 cluster 拆开的已知取舍。
  该 run 也不参与整体缩放，所以其 advance 溢出仍然存在。
- 整体缩放按 advance fit，不按 ink bounds fit；如果 glyph ink 在 advance box 之外，
  缩放后仍可能有 ink 溢出。没有额外的最小 scale，极端的 fallback advance 差会让
  fallback 文字显著缩小。
- 一个 glyph run 内所有 group 共享同一个 scale，scale 取最小值；同 run 中原本能放进
  cell 的 group 也会被一起缩小。
- composition 当前没有 cell map，仍走未对齐的文本路径；需要单独构造 composition
  cell map 才能套用本方案，不能声称已经覆盖。
- pending glyph run 仍使用每次调用内的多个 vector；尚未改成 flat arena。它是当前
  临时内存上限最明确的可优化点，但不影响定位语义和缓存结果。
- 本方案不对纵向网格、行高、baseline 做修改；决策 10 的整体缩放只改变 glyph ink
  的绝对高度，不改变 baseline 或行高。
