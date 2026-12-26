# Design decisions

Why the API is the way it is, and what each choice gives up.

## A state acts as its value

**Decision:** a `State<T>` reads as a `const T&` and is written with `=`, `+=`, `-=`, `++` and
`--`. The words `value()`, `set()`, `update()` and `copy()` do the same where a word is clearer.

**Why**

- `count = count + 1` reads as normal C++, and needs no new word.
- Reading makes no copy. A copy of a large value is slow, so it has its own word, `copy()`.
- `value()` and not `get()`: `get()` makes a state look like a `std::unique_ptr`, which it is not.

**What it gives up**

- `auto now = count;` is a second handle to the same state, not its value.
- A line such as `count += 1` does not show that it redraws a part of the screen.
- A reference to the value is good only until the next write.

**Not chosen**

- Only words, as in `count.set(count.value() + 1)`: it shows that `count` is a state, but hides
  a simple sum.

## A name in the theme says what kind of value it is

**Decision:** the fonts of a `Theme` are `titleFont`, `bodyFont`, `labelFont` and `captionFont`.

**Why**

- `currentTheme().title` reads as the title of the theme or of the app, so as a string.
- The value is a `Font`: a family, a size and a weight.

**What it gives up**

- The names are longer. The font and the color of a text are given apart.

**Not chosen**

- `titleStyle`: it suggests that the color is in it too, but a theme has its text colors apart.
- `textStyle.title`: one more level to read, and `title` alone still says nothing.

## A state that other threads write is read with copy()

**Decision:** a `SharedState<T>` has `set()`, `update()` and `copy()`. It has no `value()`,
no `+=` and no `++`, and it never hands out a reference to its value.

**Why**

- Another thread may write the value at any moment, so a reference to it would not be safe.
- `copy()` says in the code what the read costs.

**What it gives up**

- A large value is copied for each read. A `SharedState<std::shared_ptr<const T>>` avoids it.

## A thread for the UI belongs to a section

**Decision:** an app runs slow or endless functions with `startSectionThread(f)` or
`prepareSectionThread(f)`, not with a thread of its own. The section owns the thread. The function
publishes values, and the UI thread takes each one over between two frames.

The names say what it costs and how long it lasts: a thread starts, and it is the section's.

**Why**

- `std::thread` in the place of `std::jthread` compiles, and ends the program when it is
  destroyed. An exception in either ends the program too.
- Only the UI thread changes the value that the screen shows, so `value()` can look at it
  without a copy or a lock, also in a button's action.

**What it gives up**

- `publish(value)` copies the value for each call, also when no frame shows it.
- The UI thread waits for the function when the section leaves the screen. One that never
  asks whether to return holds up the window. After 100 ms the error handler is told.
- Input that changes while the thread runs, such as a pause button, still needs a
  `SharedState`.

**Not chosen**

- `runInBackground` and `backgroundJob`: they hide that a thread starts.
- `threadWhileShown`: it sounds as if a minimized window ends the thread. It does not.
- `startThreadOnce`: "once" does not say when the thread ends.
- A plain `start()`: it stands in a button's action, far from the line that prepares the thread.
- Coroutines, for now: a dangling capture in one compiles. They could come later on top of this.
- `std::execution`: it is C++26, and Miune is C++23.
