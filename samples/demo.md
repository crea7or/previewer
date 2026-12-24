# Previewer demo

A paragraph with **bold**, *italic*, ***both***, ~~struck~~ and `inline code`, a
[web link](https://example.com), an [anchor link](#tables), and an autolink https://example.org.
Entities: &copy; &rarr; &#9731; and emoji 🎉. Кириллица, 日本語.

## Lists

- First item
- Second item with `code`
  - Nested item
    1. Numbered
    2. Inside
- [x] Finished task
- [ ] Open task

9. Nine
10. Ten

    A second paragraph in item ten.

## Quotes and notes

> A quote with two paragraphs.
>
> The second one.
>
> > And a nested quote.

> [!NOTE]
> Useful information.

> [!WARNING]
> Something that needs care.

## Tables

| Name | Purpose | Size |
|:-----|:-------:|-----:|
| md4c | Markdown parsing with a rather long description that must wrap in a narrow pane | 200 KB |
| lunasvg | **SVG** rendering, see [site](https://github.com/sammycage/lunasvg) | 600 KB |

## Code

```cpp
// Highlighted by the same lexers as source files
template <typename T>
constexpr T square(T value) { return value * value; }
```

```rust
fn main() { println!("{}", square(4)); }
```

```
plain text block
```

### Images

![red dot](data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAUAAAAFCAYAAACNbyblAAAAHElEQVQI12P4//8/w38GIAXDIBKE0DHxgljNBAAO9TXL0Y4OHwAAAABJRU5ErkJggg==) A linked file: ![logo](logo.png)

---

A footnote[^1] at the end.

[^1]: The footnote text.
