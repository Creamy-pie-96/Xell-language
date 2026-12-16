# Dialects (`.xesy`)

This section explains how Xell supports custom syntax dialects. See [Dialect conversion](../../Documentation/docs/tooling/dialect-conversion.md) for the full reference.

## Creating a dialect

```bash
xell --gen_xesy my.xesy
```

The file can rename keywords (`[KeyWords]`), respell operators (`[Operators]`), change the block layout (`[Meta] layout`) and override grammar rules (`[PEG]`).

## Using a dialect: `@grammar`

A source file selects its dialect with an `@grammar` line. For example, with `fn = "def"` in `my.xesy`:

```xell
@grammar "my.xesy"

def double(x): give x * 2 ;
print(double(4))
```

## Converting between dialects

```bash
xell --revert script.xel my.xesy    # canonical Xell -> dialect (adds @grammar)
xell --convert script.xel           # dialect -> canonical Xell (drops @grammar)
```

Both commands rewrite the file in place.

## Best practices

- Keep one dialect per project or directory when possible.
- Version-control `.xesy` files with source.
- Prefer clear renames over ambiguous replacements.
