# Miune vs Jetpack Compose — side-by-side API comparison

This document maps every major Jetpack Compose API to its Miune
equivalent, with real code from both sides. It assumes Jetpack Compose
(Kotlin) on the left and Miune (C++23) on the right.

---

## 1. The big picture

| Concept | Jetpack Compose (Kotlin) | Miune (C++) |
|---------|--------------------------|------------------|
| UI is built from | `@Composable` functions | functions returning an `Element` |
| Recompose trigger | a `MutableState` read inside a composable | same model: `MutableState` reads register dependencies |
| Recomposition scope | every `@Composable` function (compiler-managed) | every section placed by name, or `Section(fn, args...)` |
| State storage | `remember` / `rememberSaveable` slots | `watch(v)` / `keep<T>(args...)` / `keepResultOf(function)` |
| Node identity | slot table, compiler-generated keys | positional reconciliation + optional `Modifier.key(...)` |
| Units | `dp` / `sp` (density-independent) | plain ints/floats in DIPs (96 dpi logical px) |
| Theme | `MaterialTheme { ... }` + `MaterialTheme.colorScheme` | `WithTheme(theme, ...)` + `currentTheme()` |
| Host loop | Android framework / Compose Desktop `Window` | `App(Modifier{}.title(...).size(...), Root).run()` |

---

## 2. The same app, both languages

A counter with a bonus toggle and conditional content:

**Jetpack Compose**

```kotlin
@Composable
fun CounterApp() {
    var count by remember { mutableStateOf(0) }
    var enabled by remember { mutableStateOf(true) }

    Column(Modifier.fillMaxSize().padding(24.dp)) {
        Text("Count: $count", fontSize = 24.sp,
             fontWeight = FontWeight.Bold,
             color = MaterialTheme.colorScheme.primary)

        Row(Modifier.fillMaxWidth()) {
            Button(onClick = { count-- }, modifier = Modifier.weight(1f)) { Text("-1") }
            Spacer(Modifier.width(8.dp))
            Button(onClick = { count++ }, modifier = Modifier.weight(1f)) { Text("+1") }
        }

        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Text("Bonus")
            Spacer(Modifier.weight(1f))
            Switch(checked = enabled, onCheckedChange = { enabled = it })
        }

        if (enabled) {
            Surface(color = Color(0x1A0F7B0F)) {
                Text("Bonus visible!", color = Color(0xFF0F7B0F),
                     modifier = Modifier.padding(12.dp))
            }
        }
    }
}
```

**Miune**

```cpp
static Element CounterApp() {
    auto count   = watch(0);      // like remember { mutableStateOf(0) }
    auto enabled = watch(true);

    return Column(
        Modifier{}.fillMaxWidth().fillMaxHeight().padding(24),
        Text("Count: " + std::to_string(count),
             {.font = Font{"Segoe UI", 24, FontWeight::Bold}, .color = currentTheme().primary}),

        Row(Modifier{}.fillMaxWidth(),
            Button("-1", Modifier{}.weight(1).clickable([count] { count = count - 1; })),
            Spacer(Modifier{}.size(8, 0)),
            Button("+1", Modifier{}.weight(1).clickable([count] { count = count + 1; }))),

        Row(Modifier{}.fillMaxWidth(),
            Text("Bonus"),
            Spacer(Modifier{}.weight(1)),
            Switch(enabled, Modifier{}.clickable([enabled] { enabled = !enabled; }))),

        If(enabled,
           Box(Modifier{}.fillMaxWidth().background(Colors::success.withAlpha(0x1A))
                         .cornerRadius(10).padding(12),
               Text("Bonus visible!", {.font = Font{"Segoe UI", 14}, .color = Colors::success}))));
}
```

---

## 3. State & composition

| Jetpack Compose | Miune | Notes |
|-----------------|------------|-------|
| `mutableStateOf(0)` | `State<int>{0}` | outside of a section; a `State<T>` handle (implicit read, assignment write) |
| `var x by remember { mutableStateOf(0) }` | `auto x = watch(0)` | slot survives recomposition |
| `x` read / `x = 5` write | `x` or `x.value()` / `x = 5` or `x.set(5)` | reads/writes via the `State<T>` handle |
| `remember { HeavyObject() }` | `keep<HeavyObject>(args...)` | kept while the section is on the screen |
| `@Composable fun Foo()` | `Element Foo()` | returns the UI it describes |
| automatic composable boundary | `Foo` in a child list, or `Section(Foo, args...)` | calling `Foo()` instead builds it inline, without a boundary |
| `if` / `for` inside composables | `If(...)`, `For(...)`, `ForEach(items, keyedBy(&Item::id), ItemRow)` | removed sections are deactivated |
| `MutableStateFlow(v)` + `collectAsState()` | `CrossThreadState<T>(v)` | written on any thread; reading it in a section is enough |
| `produceState { ... }` | `startSectionThread(f)` | on a thread of its own, which ends with the section |
| `flow.update { it + 1 }` | `++shared` | changes the value in place |
| `derivedStateOf {}` | — (roadmap) | |
| `snapshotFlow {}` | — (roadmap) | |
| `rememberSaveable` | — (not implemented) | |
| `CompositionLocalProvider` | — (not implemented) | |

**Key difference**: Kotlin lambdas capture safely by reference (the compiler
keeps the frame alive); C++ lambdas must capture by value —
`State` handles are cheap copies that share storage. Do not capture stack
references in handlers or sections, they run after the function has returned.

---

## 4. Modifier chain

| Jetpack Compose | Miune |
|-----------------|------------|
| `Modifier.padding(16.dp)` | `Modifier{}.padding(16)` |
| `Modifier.padding(horizontal = 12.dp, vertical = 8.dp)` | `Modifier{}.padding(12, 8)` |
| `Modifier.padding(start=4.dp, top=8.dp, end=4.dp, bottom=8.dp)` | `Modifier{}.padding(4, 8, 4, 8)` |
| `Modifier.size(100.dp)` | `Modifier{}.size(100, 100)` |
| `Modifier.width(100.dp)` / `Modifier.height(50.dp)` | `Modifier{}.width(100)` / `Modifier{}.height(50)` |
| `Modifier.fillMaxWidth()` | `Modifier{}.fillMaxWidth()` |
| `Modifier.fillMaxHeight()` | `Modifier{}.fillMaxHeight()` |
| `Modifier.fillMaxSize()` | `Modifier{}.fillMaxWidth().fillMaxHeight()` |
| `Modifier.background(color)` | `Modifier{}.background(color)` |
| `Modifier.clip(RoundedCornerShape(8.dp))` | `Modifier{}.cornerRadius(8)` |
| `Modifier.border(1.dp, color)` | `Modifier{}.border(color, 1.f)` |
| `Modifier.clickable { ... }` | `Modifier{}.clickable(fn)` |
| `Modifier.pointerInput(Unit) { ... }` | `Modifier{}.pointerInput([](const PointerEvent& e) { ... })` |
| `Modifier.pointerHoverIcon(PointerIcon.Hand)` | `Modifier{}.cursor(Cursor::Hand)` |
| `Modifier.onKeyEvent { ... }` | `Modifier{}.onKey([](const KeyEvent& e) { ...; return true; })` |
| `onKeyEvent { if (it.key == Key.Spacebar) ... }` | `Modifier{}.shortcut(Key::Space, fn)` / `.shortcut(Key::S, Mods::Ctrl, fn)` / `.shortcut(Char{'+'}, fn)` |
| `it.isCtrlPressed` | `e.ctrl()` / `e.mods.has(Mods::Ctrl)` |
| `Modifier.weight(1f)` (Row/Column scope) | `Modifier{}.weight(1.f)` (any child) |
| `Modifier.align(Alignment.CenterHorizontally)` (scope) | `Modifier{}.align(Modifier::Align::Center)` |
| `TooltipBox(tooltip = { PlainTooltip { Text("...") } }) { ... }` | `Modifier{}.tooltip("...")` |
| `Modifier.key("id")` | `Modifier{}.key("id")` |
| `Modifier.then(other)` / element composition | — (one instance per option) |

---

## 5. Widgets / sections

| Jetpack Compose | Miune |
|-----------------|------------|
| `Text("hi", fontSize = 20.sp, fontWeight = FontWeight.Bold, color = ...)` | `Text("hi", {.font = Font{"Segoe UI", 20, FontWeight::Bold}, .color = color})` |
| `Button(onClick = { }) { Text("Go") }` | `Button("Go", Modifier{}.clickable(fn))` (label, not content) |
| `Switch(checked = c, onCheckedChange = { })` | `Switch(c, Modifier{}.clickable(fn))` (controlled) |
| `Slider(value, onValueChange, steps)` | `Slider(valueState, {.min = .., .max = .., .steps = ..}, m)` (controlled, snaps to steps) |
| `ExposedDropdownMenuBox { ... DropdownMenuItem(...) }` | `Dropdown(index, {"A", "B"}, onSelect, m)`, or `Dropdown(indexState, {"A", "B"}, m)` |
| `SingleChoiceSegmentedButtonRow { SegmentedButton(...) }` | `SegmentedButtons(index, {"A", "B"}, onSelect, m)`, or with `indexState` |
| `Column(Modifier.selectableGroup()) { RadioButton(...) }` | `RadioGroup(index, {"A", "B"}, onSelect, m)`, or with `indexState` |
| `BasicTextField(value, onValueChange)` | `TextField(value, m)` (controlled by a `State<std::string>`, UTF-8) |
| multi-line text input | `TextArea(value, m)` — word-wrap, Enter, Up/Down, vertical scroll |
| `Spacer(Modifier.size(8.dp))` | `Spacer(Modifier{}.size(8, 8))` |
| `Column { ... }` / `Row { ... }` / `Box { ... }` | `Column(m, children...)` / `Row(...)` / `Box(...)` |
| `Surface(color, shape) { ... }` | `Box(Modifier{}.background(c).cornerRadius(r), children...)` |
| `Arrangement.spacedBy(12.dp)` | `Spacer(Modifier{}.size(0, 12))` inside the column (v1) |
| `LazyColumn { items(...) { } }` | `LazyColumn(itemCount, itemHeight, m, factory)` — visible window only, nodes recycled via keys (fixed item heights) |
| `Canvas(modifier) { drawRect(...) }` | `DrawArea(Modifier, [](DrawScope& d) { d.fillRect(...); })` |
| `withTransform({ translate(..); scale(..) }) { ... }` | `d.pushTransform(Affine2D::translate(..) * Affine2D::scale(..)); ... d.popTransform();` |
| `drawPath(path, color)` | `d.fillPolygon(points, color)`, or `d.drawMesh(mesh, color)` for a large shape drawn every frame (straight edges only) |
| `drawPath(path, color, style = Stroke(..))` | `d.drawPolyline(points, color, style)`, or `d.strokePolygon(points, color, style)` for a closed line |
| `drawCircle(color, r, center, style = Stroke(2f))` | `d.strokeCircle(center, r, color, {.width = 2})` |
| `drawArc(color, start, sweep, useCenter = false, style = Stroke(2f))` | `d.strokeArc(center, r, start, sweep, color, {.width = 2})` (circles only, same angles) |
| `Stroke(width, join, cap, pathEffect = dashPathEffect(floatArrayOf(8f, 4f), phase))` | `StrokeStyle{.width = w, .dash = {8, 4}, .join = .., .cap = .., .dashOffset = phase}` |
| — (third-party chart libraries) | `LinePlot({series}, {.window = 60}, m)` — axes, legend, autoscale, rolling window |
| `Modifier.transformable(...)` | `pointerInput` writing a `State<Affine2D>` (see the README) |
| `Image(painterResource(..), contentScale = ContentScale.Crop)` | `Image(loadPng("a.png").value_or(Bitmap{}), ContentScale::Crop, m)` |
| `Card {}` / `Icon()` | — (roadmap) |

---

## 6. Layout model

Both implement the same two-pass model:

| Jetpack Compose | Miune |
|-----------------|------------|
| `Modifier.measure(Constraints)` | `Node::measure(const Constraints&, Composer&)` |
| `Modifier.layout { measurable, constraints -> ... }` | `Node::place(int x, int y)` sets absolute bounds |
| `Constraints(minWidth, maxWidth, ...)` | `Constraints{ minW, maxW, minH, maxH }` |
| `Dp` / `IntrinsicSize` | plain `int` DIPs; intrinsic sizing not implemented |
| `BoxWithConstraints` | — (roadmap) |
| `ConstraintLayout` | — (roadmap) |

---

## 7. Host / runtime

| Jetpack Compose | Miune |
|-----------------|------------|
| `setContent { }` on an Activity | `App(Modifier{}.title(...), Root).run()` |
| recomposition scheduled by the frame clock | recomposition runs inside `Composer::update()` on `WM_PAINT`; the window wakes itself when a coroutine is due |
| `LaunchedEffect { }` / coroutines | `startSectionCoroutine(fn, args...)`, again when an argument changes — real C++20 coroutines; `delay()` ≈ timer, `withFrameMillis()`/`withFrameNanos()` ≈ per-frame |
| `runOnUiThread { }` | `app.post(fn)` |
| `withFrameNanos { }` | `withFrameMillis()` / `withFrameNanos()` (resume on the next host frame) |
| `MaterialTheme.colorScheme` | `currentTheme().primary / surface / text / ...` |
| `FontWeight.Bold`, `FontSize(20.sp)` | `FontWeight::Bold`, `Font{"Segoe UI", 20, ...}` |
| `Color(0xFF0067C0)` | `Color::fromHex(0xFF0067C0)` |

---

## 8. What is NOT there yet (roadmap)

- Multi-line IME composition
- Drag-and-drop, keyboard navigation polish
- `derivedStateOf`, `snapshotFlow`, `Animatable` / `animate*AsState`-style animation APIs
- `CompositionLocal`, `rememberSaveable`, ViewModel-style state
- Intrinsic measurement, `BoxWithConstraints`, `ConstraintLayout`
- Gradients, image formats other than PNG
- D3D11/DXGI swap-chain backend
