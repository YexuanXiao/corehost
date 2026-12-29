# 0021 单色优先的彩色 glyph 检测与缓存

## 总体流程

复杂文本 run 默认使用单色文本路径。只有 DWrite 判断该 run 含有彩色 glyph 时，
才切换到 color path：

```text
renderer_complex_run_state::build
  -> 生成 run 的 text/color spans/cell map
  -> 不判断颜色，也不保存 color regions

paint_complex_run
  -> renderer_row_shaped_cache::find_or_insert
       -> text_engine::rasterize(..., cells, detect_color=true)
            -> DrawGlyphRun:
                 - face 支持颜色且 run 含彩色 glyph:
                     color_glyphs_ = true
                     跳过该 glyph run 及后续 glyph run 的 mono 收集
                 - 否则:
                     收集单色 glyph run
       -> 单色 run: 缓存 atlas regions
       -> 彩色 run: 缓存 color marker，不分配 mono regions
  -> 有 color marker:
       color_cell_atlas::find_or_add -> 绘制 color regions
       如果没有 color regions -> transient mono fallback
  -> 没有 color marker:
       绘制 mono regions；失败时走 transient mono fallback
```

## 颜色检测

`text_engine::rasterize` 接受 `detect_color` 参数，并返回本次是否检测到彩色 glyph。
只有 row shaped run 路径传入 `detect_color = true`，并且同时要求：

- `config.font.color_emoji` 为 true；
- 调用提供了 cell map。

其他 scalar/transient 单色路径不启用颜色检测。

### face 级过滤

检测先使用：

```cpp
IDWriteFontFace4::GetGlyphImageFormats()
```

如果 face 没有任何彩色 image format，直接按单色处理。彩色格式包括：

- `COLR`
- `SVG`
- `PNG`
- `JPEG`
- `TIFF`
- `PREMULTIPLIED_B8G8R8A8`
- `COLR_PAINT_TREE`

face 级 image format 缓存在 `face_modes_` entry 中，只在请求颜色检测时懒加载。

### 直接 color-run 判断

对于支持颜色格式的 face，调用：

```cpp
IDWriteFactory6::TranslateColorGlyphRun
```

- 返回 `DWRITE_E_NOCOLOR`：没有彩色 glyph，继续单色；
- 成功返回 color glyph run enumerator：存在彩色 glyph，标记为 color。

`TranslateColorGlyphRun` 是 DWrite 的权威 color-run 判断。这里不逐个 glyph 调用
`GetGlyphImageFormats`；逐 glyph 结果在部分 COLR 实现上不完整，而且直接检查 glyph
run 已经覆盖颜色判断。

### 单色 callback 内的行为

在 `DrawGlyphRun` 中：

- 如果本次调用已经检测到 `color_glyphs_`，直接返回，不继续处理后续 glyph run；
- 否则，当 `detect_color_` 打开时，先调用 `glyph_run_has_color`；
- 检测到颜色时设置 `color_glyphs_ = true`，不把该 glyph run 加入 mono 收集；
- 未检测到颜色时，按原有流程收集 mono glyph run。

`rasterize` 在 `layout->Draw` 结束后：

- `color_glyphs_ == true`：清理 pending mono state，不执行 mono alignment；
- `color_glyphs_ == false`：执行原来的 mono alignment。

因此：

- 普通单色字体只增加一次 face 级格式检查；
- 彩色 run 不执行无用的 mono glyph rasterization；
- 颜色结果返回给 `cell_atlas` 后，mono regions 被清空，不会进入 mono atlas。

## row shaped cache

`renderer_row_shaped_cache` 的 entry key 包含：

```text
row + style + text + color spans + cell map
```

entry 的值为：

- 单色 shaped atlas regions；或
- color marker，不包含 mono regions。

color marker 通过 `region_count == 0` 表示：

- 有效的单色 entry 至少有一个 region；
- 空 region 列表只用于记录 color run；
- color marker 参与同样的 key 比较和 `use_generation` 生命周期。

row cache 的行为：

- 命中单色 entry：直接复用 atlas regions；
- 命中 color marker：通知 painter 走 color path；
- 单色 miss：调用 `glyphs.find_row_runs`，将返回的 mono regions 写入 cache；
- 彩色 miss：调用 `glyphs.find_row_runs` 后不写入 mono regions，只写入 color marker；
- `finish_row` 对当前行未使用的 entry 执行 release 和淘汰；
- 行数变化或 glyph generation 变化时清空整个 cache；
- arena 的 text/color/cell/region 使用 flat storage，waste 达到一半时 compaction。

`cell_atlas::find_or_add_row_runs` 通过 `contains_color` 把检测结果交给 row cache。
检测到颜色时，该函数返回成功但不输出 mono regions。

## color cell atlas

`color_cell_atlas` 当前缓存的是：

```text
color_cache_key:
  text + color spans + cell map + foreground
    -> color_atlas_region 列表
```

成功分配的 color run 保存在 `region_cache_` 中；重复 run 直接复用 regions，不重新
rasterize。颜色结果只存在于 atlas pixels 和 `region_cache_`，没有 layer alpha 副本。

没有完整的文本负缓存。普通单色 run 在进入 color cache 前已经由 row shaped cache
判定为无颜色；只有 color marker run 才调用 color path。

color atlas 的像素存储和 region cache 在增长或重置时清空；分配失败会回滚 shelf，
失败结果不作为可用 region 缓存。

## complex run state 与 painter

`renderer_complex_run_state` 只保存当前行的：

- run 的 text/color/cell spans；
- start/end、foreground、alpha、style、blink 状态。

它不保存 color regions，也不在 build 阶段调用 color cache。

`paint_complex_run` 先查询 row shaped cache：

- `contains_color == false` 且 mono regions 非空：绘制 mono regions；
- `contains_color == true`：调用 `glyphs.find_color` 获取 color regions 并绘制；
- `contains_color == true` 但 color regions 为空：记录日志并走 transient mono
  fallback，避免 run 完全消失；
- mono regions 为空：走 transient mono fallback。

`config.font.color_emoji == false` 时，颜色检测被禁用，复杂 run 只走单色路径。

## 当前缓存关系

- `cell_atlas`：scalar/fallback/mask/transient glyph cache；row run 的 atlas 分配。
- `renderer_row_shaped_cache`：按 row/style/text/color/cell map 缓存 mono regions
  或 color marker。
- `cell_atlas`/`renderer_row_shaped_cache` 的 color marker 和 row run 结果共同表达
  单色/彩色分类。
- `color_cell_atlas::region_cache_`：成功 color run 的 regions。
- `renderer_glyph_cache`：持有两个 atlas，并维护 image visibility 状态。
- `text_engine::face_modes_`：推荐 rendering mode 和按需加载的 face image formats。

## 性能与边界

- face 级 image format 先过滤普通单色字体，避免调用 color translation。
- 只有 color-capable face 才调用 `TranslateColorGlyphRun`。
- 检测到首个 color glyph 后跳过本次 run 的其余 glyph run。
- 检测到 color 时不执行未使用的 mono alignment。
- color run 的 row cache marker 避免后续重复单色检测；color region cache 避免重复
  color rasterization。
- color atlas 分配失败时会重新进入 transient mono fallback。
- color marker 使用 row cache 的现有 key 和 arena，不增加完整文本字符串缓存。

## 验证

- 单色复杂 run：颜色检测返回 false，单色 glyph 正常生成。
- 彩色 emoji run：颜色检测返回 true；row cache 写入 color marker；painter 走
  color path。
- row cache 重复查询 color marker：第二次命中 marker，不重新执行单色检测。
- row cache 混合 color/monochrome run 不保留中间 mono regions；单色 run 仍缓存
  mono regions。
- `config.font.color_emoji == false`：颜色检测被禁用，emoji run 不走 color path。
- color atlas 分配失败：保留 transient mono fallback。
- 宽 cell、RTL、split-cell、color cache 测试通过。
- Release 全构建通过；`UiText.*`、`Window.RendererView*` 测试通过。
- Debug+ASAN 的 `test_text_metrics` 通过；检测到 color 时跳过的 mono alignment
  不会触发 `cell_level_seen_count_` 断言。
