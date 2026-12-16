# Modules and Imports

This section explains how to split code into modules and import it safely.

## Basic `bring`

```xell
bring * from "math_utils.xel"
```

## Selective import

```xell
bring add, sub from "math_utils.xel"
print(add(2, 3))
```

## Alias import

```xell
bring add from "math_utils.xel" as plus
print(plus(1, 2))
```

## Module alias

```xell
module math_utils:
    export fn add(a, b):
        give a + b
    ;
;

bring math_utils as M
print(M->add(5, 6))
```

## Module definition

```xell
module math_utils:
    fn add(a, b):
        give a + b
    ;
;
```

## Export declaration

```xell
export fn add(a, b):
    give a + b
;

export class Counter:
    value = 0
;
```

## `requires` declaration

```xell
module app:
    requires math, fs
;
```

You can also require paths/chains depending on your module shape.

```xell
module app:
    requires algebra, geometry of math
;
```

## Eager loading with `@eager`

By default imports may be lazy. Use `@eager` to force immediate load.

```xell
@eager bring * from "config.xel"
@eager bring * from "db.xel"
```

## Module metadata

Module objects expose metadata such as:

- `__name__`
- `__exports__`
- `__submodules__`
- `__module__`
- `__version__`
- `__cached__`
- `__args__`

```xell
bring my_mod from "my_mod.xel"
print(my_mod->__name__)
print(my_mod->__exports__)
```

## Practical pattern

```xell
# file: lib/math.xel
export fn sq(x):
    give x * x
;

# file: main.xel
bring sq from "lib/math.xel"
print(sq(9))
```
