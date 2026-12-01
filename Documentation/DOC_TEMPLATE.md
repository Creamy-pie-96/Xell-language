# {Feature Name}

> **Previous:** [{Previous Page}]({previous-page}.md)  
> **Next:** [{Next Page}]({next-page}.md)

---

{1-3 sentences: what this feature is, where it fits in Xell, and how it differs from its closest sibling (e.g. "Unlike structs, which are value types, ...").}

---

## Quick Reference

| Keyword/Syntax | What it does | Minimal example |
|----------------|--------------|-----------------|
| `{syntax 1}` | {one-line description} | `{one-line example}` |
| `{syntax 2}` | {one-line description} | `{one-line example}` |
| `{syntax 3}` | {one-line description} | `{one-line example}` |

---

## Defining a {Feature}

{One sentence on how you define it.}

```xell
{minimal but complete definition}
```

- {Rule 1: how the block ends, required parts, etc.}
- {Rule 2}
- {Rule 3}

---

## {Main Concept 1}

{Short explanation: what it is and when you use it.}

```xell
{example}
```

- {Behavior note 1}
- {Behavior note 2}

### {Sub-concept 1a}

{Explanation.}

```xell
{example with output in comments}
print(x)   # expected output
```

### {Sub-concept 1b}

{Explanation.}

```xell
{example}
```

---

## {Main Concept 2}

{Explanation.}

```xell
{example}
```

### Rules

| Case | Behavior |
|------|----------|
| {case A} | {what happens} |
| {case B} | {what happens} |

```xell
{example showing the rules, with OK / error comments}
let a = ...
a->ok()        # OK
a->bad()       # {ErrorName}: {short reason}
```

---

## {Protocol / Magic Method Section (if applicable)}

| Operator / Call | Magic Method |
|-----------------|--------------|
| `{op}` | `{__method__}` |

### `{__method__}` - {Short Title}

{When it is called and what it should return.}

```xell
{example}
```

---

## Complete Example

{One realistic example combining the main features of this page.}

```xell
{full example, 20-40 lines}
```

---

## What NOT to Do

### 1. {Mistake title}

```xell
{wrong code}   # {error or wrong result}
```

**Why it fails:** {mechanism - what the parser/interpreter actually does.}

```xell
{correct code}   # correct
```

### 2. {Mistake title}

```xell
{wrong code}   # {error}
```

**Why it fails:** {mechanism.}

### 3. {Mistake title}

```xell
{wrong code}   # {error}
```

**Why it fails:** {mechanism.}

---

## See Also

- [{Related Page 1}]({related-1}.md) - {one-line reason}
- [{Related Page 2}]({related-2}.md) - {one-line reason}
- [{Related Page 3}]({related-3}.md) - {one-line reason}

---

**Previous:** [{Previous Page}]({previous-page}.md)  
**Next:** [{Next Page}]({next-page}.md)

---

<!--
AUTHORING CHECKLIST (delete before publishing)

Structure
- [ ] Title + Previous/Next nav at the top AND bottom
- [ ] Intro is short and bold-marks key terms (**reference types**, **immutable**)
- [ ] Quick Reference table covers every keyword/syntax on the page
- [ ] Sections go: define -> basic use -> advanced -> protocols -> complete example -> NOT to Do -> See Also

Examples
- [ ] Every example is runnable Xell and shows expected output in a `#` comment
- [ ] Mark valid and invalid lines in comments (OK, error) and name the error (ImmutabilityError, TypeError, ...)
- [ ] Blocks end with `;` and use `->` for member access, `give` for return
- [ ] Keep examples minimal; one idea per code block

Accuracy
- [ ] Only document behavior that exists in the interpreter; mark placeholders
      (e.g. "Currently a placeholder - documents intent but generates no code")
- [ ] Every "What NOT to Do" entry has a "Why it fails" explaining the mechanism
- [ ] No leftover notes to self (e.g. "Actually, from source: ...") in the final text
- [ ] Links in See Also all resolve
-->
