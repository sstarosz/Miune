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
