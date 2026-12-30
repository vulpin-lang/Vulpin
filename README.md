<p align="center">
  <img src="https://github.com/user-attachments/assets/51d3e623-a1ab-4ea1-b36a-e6c0944223fd" width="100%" alt="Banner">
</p>

<p align="center">
  <strong>Vulpin</strong> is a tiny, <em>single character command scripting language</em> that runs on top of <strong>Nasm</strong>!<br>
  It was designed to let you <strong><em>write the smallest possible program's</em></strong>.
</p>


<p align="center">
    <img src="https://img.shields.io/github/stars/vulpin-lang/Vulpin?style=for-the-badge&color=fab387&labelColor=313244">
    <img src="https://img.shields.io/github/forks/vulpin-lang/Vulpin?style=for-the-badge&color=89dceb&labelColor=313244">
    <img src="https://img.shields.io/github/issues/vulpin-lang/Vulpin?style=for-the-badge&color=f38ba8&labelColor=313244">
    <img src="https://img.shields.io/github/license/vulpin-lang/Vulpin?style=for-the-badge&color=a6e3a1&labelColor=313244">
    <br>
    <img src="https://img.shields.io/github/last-commit/vulpin-lang/Vulpin?style=for-the-badge&color=cba6f7&labelColor=313244">
    <img src="https://img.shields.io/github/repo-size/vulpin-lang/Vulpin?style=for-the-badge&color=74c7ec&labelColor=313244">
    <img src="https://img.shields.io/github/languages/code-size/vulpin-lang/Vulpin?style=for-the-badge&color=f9e2af&labelColor=313244">
</p>

<hr>

# <img src="https://github.com/user-attachments/assets/0028ea3a-27d4-4e5f-9f16-bcd33067c788" width="25" alt="installation"> Installation
- <p>Go to Vulpin Website</p>
<link href="https://vulpin.fluxCast.dev"/>

- Then tab to the Download button on novbar

- Download and Install the version of Vulpin that you want! 

or Download source!

```
./build.sh
```

If you got Permission Denied, You didn't run them as Root.

## <img src="https://github.com/user-attachments/assets/19e80f7d-ace6-4c9e-b377-e701a806f5ee" width="28" alt="Quick Start"> Quick Start

1. **Create a `.vul` file**. Like `hello.vul`:
   ```basic
   G "Hello World!"
   G 'Hello World :D'
   ```
2. **Run it**:
   ```basic
   vulpin hello.vul
   ```

> [!TIP]
> You can remove spaces in your app! don't worry about it! Because if you do that you can build your smallest program like this:
>
> ```G"Hello World"```

---



## <img src="https://github.com/user-attachments/assets/2acde320-8df3-4662-9dc8-2831c7a147f3" width="28" alt="basic syntax"> Basic Syntax

```basic
name="Armin"
G"Hello"           # Prints with newline
P"Loading..."      # Prints without newline
G 5 + 3            # Prints 8
Gname            # Prints value of variable name
```

> [!NOTE]
> Dividing two integers gives an integer, truncated toward zero: `G 7/2` prints `3` and `G -7/2` prints `-3`. Use a float for a fractional result (`G 7.0/2` prints `3.5`), and `math.floor()` to round a float down.

---

### <img src="https://github.com/user-attachments/assets/831a82a9-063b-4763-838a-984a5aa48183" width="24" alt="output"> Output

```text
Hello
Loading...8
Armin
```

---

### <img src="https://github.com/user-attachments/assets/9f795b05-7551-4df0-9448-fbe44acf9461" width="24" alt="input"> Input

```basic
K user "Your name: "
G"Hi, " + user

# Typed input (invalid → default value)
K age"Age: "I        # Integer (default 0)
K price"Price: "F    # Float (default 0.0)
K letter"Guess: "L   # Single letter (default "")

Kinput"K can write like this! :)"
```

**Type characters for `K`:**
| Char | Type | Default if invalid |
|------|------|--------------------|
| `I` | Integer | `0` |
| `F` | Float | `0.0` |
| `N` | Number (int/float) | `0` |
| `L` | Single letter | `""` |
| `W` | Word (letters only) | `""` |
| `E` | Lowercase only | `""` |
| `U` | Uppercase only | `""` |
| `A` | Letters + spaces | `""` |
| `P` | Alphanumeric + spaces | `""` |

---

### <img src="https://github.com/user-attachments/assets/c98fffff-ba0f-45a7-a5d0-9217494d42f3" width="24" alt="vars"> Variables

```basic
x=10               # Direct assignment
name="Vul"

A"x"+5             # x = x + 5
S"name""Vul""VUL"  # Replace in string
D"y"               # Delete variable
```


**String shortcuts:**
| Shortcut | Method | Example (`$msg.S`) |
|----------|--------|-------------------|
| `.U` | `upper()` | `"hello".U` → `"HELLO"` |
| `.L` | `lower()` | `"HELLO".L` → `"hello"` |
| `.S` | `strip()` | `" hi ".S` → `"hi"` |
| `.T` | `title()` | `"hi there".T` → `"Hi There"` |
| `.C` | `capitalize()` | `"hello".C` → `"Hello"` |

---

### <img src="https://github.com/user-attachments/assets/d7eec980-4168-4866-8963-052b624f5bfe" width="17" alt="lists dicts sets"> Lists, Dicts & Sets

```basic
l=[1, 2, 3]
G l              # [1, 2, 3]
G l[0]           # 1
G l[-1]          # 3 (negative index counts from the end)
l[0]=99          # index assignment
G l              # [99, 2, 3]

d={"a":1, "b":2}
G d["a"]         # 1
d["c"]=3         # add/overwrite a key
G d              # {"c": 3, "b": 2, "a": 1}  (Dict/Set order is unspecified)

s={1, 2, 3}      # a set is just a brace-list with no ":"
G s+{4}          # union
G s-{2}          # difference

empty={}         # empty braces are always an empty Dict
```

**Membership**, with `in`:

```basic
? 2 in s
    G"found it"
;
```

**Built-in functions:**
| Function | Does | Example |
|----------|------|---------|
| `len(x)` | length of a List/Dict/Set/Str | `len(l)` → `3` |
| `push(l, v)` | append `v` to List `l` (mutates) | `push(l, 4)` |
| `pop(l)` | remove & return the last item | `pop(l)` |
| `keys(d)` | List of a Dict's keys | `keys(d)` |
| `values(d)` | List of a Dict's values | `values(d)` |

> [!NOTE]
> Lists, Dicts and Sets are references, same as in Python — assigning or passing one around shares the same data, so `push`/`pop`/index-assign inside a function are visible to the caller.

---

### <img src="https://github.com/user-attachments/assets/964fcfdf-9855-48ef-be8e-534e7115cd84" width="24" alt="delay"> Delay

```basic
D1          # wait 1 second
D0.5        # wait 0.5 seconds
D delay    # wait the value of variable
```

---


### <img src="https://github.com/user-attachments/assets/56767662-3b77-45bf-aa31-681462533dec" width="24" alt="modules"> Imports

## Create a module's
```basic
Fadd(a,b)
Ra+b
~
```
## Import vulpin module's with ```U```.

```basic
U"mymodule"
G(mymodule.add(5,3))
```

## Plugins

You can import module's as auto mode with plugin's, Just you have to Create a folder called `vinit` in the same direction.

like:
```
Vulpin/
├── app.vul
└── vinit/
    └── mymodule.vul
```

you can use plugin in the app.vul only like this:

```basic
G(add(5,3))
```

See? no need to call modules.

##### Fun Fact
`os.system()` and `os()` and `o()` are the same!
and you can write like: `o"echo hi"!!` with no `()`!!

## <img src="https://github.com/user-attachments/assets/2ce5dc5e-fe63-41c4-8b6d-23f52d1ace43" width="28" alt="control flow"> Control Flow

### <img src="https://github.com/user-attachments/assets/d3ba96a7-bb3a-46b7-8509-88829c748df6" width="24" alt="if else"> If / Else

```basic
score=85
? score m 90 # m means >=
    G"A"
:
? score m 80 # m means >=
    G"B"
:
    G"C"
;
;
```

and also `<=` means `l` if you want to use.


### <img src="https://github.com/user-attachments/assets/ff974a8a-517e-424b-b0de-f77539cd49e7" width="24" alt="jump"> Conditional Jump

```basic
x=5
? x > 3 J skip
G"Not printed"
L skip
G"Printed"
```

### <img src="https://github.com/user-attachments/assets/d78f21dc-fdf1-42a6-bce3-b62fc3273604" width="24" alt="while"> While Loop

```basic
i=0
@ i < 5
    G i
    i=i+1
&
```

### <img src="https://github.com/user-attachments/assets/fc86487c-e51d-4269-a978-d4d3ba4f7f94" width="24" alt="infinite loop"> Infinite Loop

```basic
@1
    G"Running forever..."
&
```

### <img src="https://github.com/user-attachments/assets/04da2a24-041d-44b7-b473-2422b46dbbd2" width="24" alt="for range"/> For‑Range Loop

```basic
O i 0 5            # 0,1,2,3,4
    G i # or Gi
&

O x 10 0 -2        # 10,8,6,4,2
    G x # or Gx
&
```

### <img src="https://github.com/user-attachments/assets/3fb974bb-df9a-43a1-95e0-cc15b953d85b" width="24" alt="switch case"> Switch / Case

```basic
fruit="apple"
W fruit
V"banana"
G"yellow"
V"apple"
G"red or green"
N
G"unknown"
Z
```

### <img src="https://github.com/user-attachments/assets/c8185731-11df-4a17-b7c4-ed64db211937" width="24" alt="lables and jumps"> Labels & Jumps

```basic
J end
G"Skipped"
L end
G"Done"
```

---

## <img src="https://github.com/user-attachments/assets/38ebe561-eb9a-47c5-bff0-c5d8d778637a" width="28" alt="Functions"> Functions and global var

### Functions
```basic
F add(a, b)
    R a + b
~

G add(3, 4)       # 7

F greet(name)
    G"Hello " + name
~

greet("World")
```

### Global Variables

like this!

```
l score=10
F add_score()
    l score=score+5
    G "Score updated!"
~
G "Before: "
G score

add_score()

G "After: "
G score
```

---

## <img src="https://github.com/user-attachments/assets/d8ef8c58-2ef7-44d0-a88e-b53019e424ab" width="28" alt="error handling"> Error Handling

```basic
T
    x=10
    y=0
    G x/y        # division by zero!
C"err"
    G"Error: " + err
Y
G"Continues..."
```

### <img src="https://github.com/user-attachments/assets/831a82a9-063b-4763-838a-984a5aa48183" width="24" alt="output"> Output

```text
Error: division by zero
Continues...
```

---

## <img src="https://github.com/user-attachments/assets/9d3da031-73c9-4067-a40d-deebb60c8835" width="28" alt="complete examples"> Complete Examples

### <img src="https://github.com/user-attachments/assets/f8d02dc9-ba0a-4475-a631-ce85ad7165c1" width="24" alt="hello world"> Hello World

```basic
G"Hello World"
```

### <img src="https://github.com/user-attachments/assets/79d007f1-9cca-47da-96c5-1dfa7e5098b7" width="24" alt="guess"> Guessing Game

```vul
U"random"
secret=random.randint(1,10)
tries=0
L guess
Knum"Guess (1-10): ""I"
tries=tries+1
? num=secret
    G"Correct! Tries: "+tries
    Q
:? num<secret G"Higher"
: G"Lower"
;
J guess
```

### <img src="https://github.com/user-attachments/assets/b7a3242b-1936-465e-90cf-63a2320848dc" width="24" alt="factory"> Factorial

```basic
F factorial(n)
    ? n<=1
        R 1
    ;
    R n*factorial($n-1)
~

G factorial(5)   # 120
```

---

## <img src="https://github.com/user-attachments/assets/968fadce-56ac-4a60-9a3e-bf8d54a152fd" width="28" alt="information"> Checking vul version

To check the version of Vul you are running:

```bash
vulpin version
```

Output:
```text
Vulpin 1.0.1
```

---

## <img src="https://github.com/user-attachments/assets/19e80f7d-ace6-4c9e-b377-e701a806f5ee" width="28" alt="Quick Start"> Vasm

You can have access to registers in Vulpin easily!
```basic
m rax, 10
m rbx, 5
add rax, rbx
G rax
cmp rax, 15
je correct
G"bad"
jmp done
L correct
G"ok"
L done
```

### for a another example:
```basic
m rax, 2
m rbx, 3
add rax, rbx
G rax
```

### you'll need it!

| VASM shortcut | Assembly instruction | Purpose                 |
| ------------- | -------------------- | ----------------------- |
| `m`           | `mov`                | Move data               |
| `a`           | `add`                | Addition                |
| `s`           | `sub`                | Subtraction             |
| `u`           | `mul`                | Unsigned multiplication |
| `d`           | `div`                | Unsigned division       |
| `i`           | `inc`                | Increment               |
| `e`           | `dec`                | Decrement               |
| `c`           | `cmp`                | Compare                 |
| `j`           | `jmp`                | Jump                    |
| `z`           | `jz`                 | Jump if zero            |
| `n`           | `nop`                | No operation            |
| `p`           | `push`               | Push onto stack         |
| `o`           | `pop`                | Pop from stack          |
| `r`           | `ret`                | Return                  |
| `x`           | `xor`                | Bitwise XOR             |
| `t`           | `test`               | Test bits               |
| `h`           | `syscall`            | System call             |

---

# <img src="https://github.com/user-attachments/assets/8f8e61bd-0bfb-43ff-a569-691c73709268" width="35" alt="fix"> Troubleshooting

Let's fix your **problems**!

- Python Type Hint Syntax Error:
  this is known error in new Vulpin version like you can see it at most in version `0.5` but thats easy to fix!
  - on ***vulpin 0.5*** this error might be in line of `682` or line of `77` or etc...!
    take a look at here to see how to fix: https://github.com/orgs/community/discussions/199748
---

## <img src="https://github.com/user-attachments/assets/8a34dc5a-2a5c-463f-9ab9-b2c284d035dc" width="28" alt="sotn"> Some of the *notes*

- **Spaces** are optional after commands. `G"Hi"` and `G "Hi"` both work.
- **The dot operator** (like `os.name`) works correctly in the latest release. If you encounter issues, use the `--debug` flag to see detailed parser output.

---

## <img src="https://github.com/user-attachments/assets/63cdbf04-c831-4ffe-a03d-f28c98cdd8fd" width="28" alt="licence"> License

MIT LICENCE.
ICONS ARE UNDER LICENCE TOO.

---

<p align="center">
  <img src="https://github.com/user-attachments/assets/36136e61-48c9-455a-a161-94e1dbb5a485" width="50" alt="party popper">
  <h4 align="center";>Happy coding with Vulpin!</h4>
</p>

---

<p align="center">Thank you:</p>
<p align="center">
<img width="50" height="50" alt="image" src="https://github.com/user-attachments/assets/bb83ee9f-46de-4510-ae50-653efc80b48f" />
</p>

