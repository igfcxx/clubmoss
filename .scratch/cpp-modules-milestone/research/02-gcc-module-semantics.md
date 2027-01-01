# GCC 16.2 C++ 模块语言规则实测：ticket 02

日期：2027-01-01。环境：`g++.exe (GCC) 16.2.0`，
`x86_64-w64-mingw32`，`-std=c++26 -fmodules`，Windows/MinGW。
标准库模块由同版本 `bits/std.cc` 以同一组参数生成 `std.gcm`。

本文的“实测”都指下面的提交探针；标准文字和 GCC 手册是来源，不是实测。
探针入口是
[`run-probes.ps1`](../probes/02-gcc-module-semantics/run-probes.ps1)。
最终一次运行 **114 项编译／链接／运行检查全部符合预期**：正例编译、链接并运行；
负例在指定阶段被拒绝；`inline-local` 的链接负例确实是链接器失败。
每次运行把复制后的源码、完整命令、退出码和日志留在被忽略的
`build/research-semantics/probes-02/run-*`，不提交 `.gcm`、对象或可执行文件。

`module;` 起头的代码块是 global module fragment（GMF）；模块声明之后的
声明区是 purview。本文的 `export import :part;` 只使用 GCC 命令行实测过的
分区拼写和缓存布局，不涉及 Xmake。

## 结论摘要

| 主题 | GCC 16.2 实测结论 |
|---|---|
| 分区、门面 | `export module M:part;` 可由主接口 `export import :part;` 重导出；外部用门面。分区只能在同模块单元内用 `import :part;`。 |
| `import std;` | 非导出导入仍让 std 类型完整、成员和结构化绑定可用；**显式写 `std::名字` 仍需要 consumer 自己 `import std;`**。`export import std;` 可用，但不是必需，不建议默认做。 |
| **默认比较（高风险）** | consumer 未 `import std;` 时，导入类里对 `std::array`／`std::optional` 的默认 `==`，以及对 `std::array` 的默认 `<=>`，在 consumer 首次使用比较时失败。现有 `ErrorContext`、`Layout`、`Evaluation` 等大量命中。当前最省事的规则是：**使用这些比较的 TU 必须 `import std;`**。 |
| 模板、常量、别名 | 导出模板、别名模板、嵌套别名／枚举、`inline constexpr` 标量和数组、inline 成员跨 importer 正常，地址一致，模板 static 共享。 |
| 实现单元 | 主实现 `module M;`，实现分区 `module M:impl;`；实现分区不导出。接口非导出声明 `int helper();` 可支撑导出的 inline 函数体，定义在实现单元；若接口中完全没声明则编译失败。 |
| 内部 helper 共享 | 同一顶层模块内优先用实现分区，或把只给非 inline 实现用的代码归并进实现单元。导出 `namespace detail` 可行但会成为公共 API；不要依赖 GCC 对实现分区定义的可见性泄漏。 |
| Windows 头 | `<windows.h>` 放 GMF，`NOMINMAX` 在 include 前定义。**GMF 里同时 include `<windows.h>` 和后续 `import std;` 会因 MinGW 头把 std 头包在 `extern "C"` 里而冲突**；在本机可先 `#include <cstdlib>` 再 `#include <windows.h>` 规避。不要放 purview。 |
| 旧头、doctest | 旧头放桥接模块 GMF，仍是全局模块；放 purview 会把声明附着到命名模块，与仍 include 旧头的 consumer 类型不同。doctest 留在普通测试 TU，且**先 `#include <doctest.h>`，后 import 使用 `std` 的模块**。 |
| 已知缺陷 | 非模板 exported inline 函数的函数局部 static 在 MinGW 上链接多重定义，见 GCC PR125301；默认比较问题未找到对应公开 bug。 |

---

## 1. 分区、门面和前向声明

### 1.1 可工作的最小分区／门面

源码：[types.cppm](../probes/02-gcc-module-semantics/partitions/types.cppm)、
[facade.cppm](../probes/02-gcc-module-semantics/partitions/facade.cppm)、
[main.cpp](../probes/02-gcc-module-semantics/partitions/main.cpp)。

```cpp
// types.cppm
export module demo:types;
export namespace demo { inline constexpr int ANSWER = 42; }

// facade.cppm
export module demo;
export import :types;

// main.cpp
import demo;
static_assert(demo::ANSWER == 42);
```

```powershell
g++ -std=c++26 -fmodules -c types.cppm -o types.obj
g++ -std=c++26 -fmodules -c facade.cppm -o facade.obj
g++ -std=c++26 -fmodules main.cpp facade.obj types.obj -o main.exe
```

三份编译、链接、运行均 exit 0。`export import :types;` 让经过门面的
consumer 看见分区的导出名。主接口也可重开同一个命名空间并声明自己的
导出函数（第 4 节的 `core` 示例）。

外部不能写分区名：

```cpp
import demo:types; // error: expected ‘;’ before ‘:’ token
```

编译错误见
[bad-external-partition.cpp](../probes/02-gcc-module-semantics/partitions/bad-external-partition.cpp)。
标准依据：[module.import]/4 规定分区导入必须出现在某模块单元的
module-declaration 之后；[module.import]/3、[module.reach] 规定导入主接口
导入其接口分区并可经导出导入扩展可见性/[module.interface]。

另外，**模块名不创建命名空间**。`export module demo;` 不会让 `ANSWER`
变成 `demo::ANSWER`；上面的 `namespace demo` 是自己写的。现有
`clubmoss` 命名空间、类型名要原样保留。

### 1.2 正确分工与“同名分区”陷阱

最终正例在
[`module-layout`](../probes/02-gcc-module-semantics/module-layout)：

```cpp
// core_detail.cppm
module core:detail;                    // implementation partition，无 export
namespace core::detail { inline auto helper() noexcept -> int { return 5; } }

// core_api.cppm
export module core:api;                // interface partition
export namespace core { auto api() noexcept -> int; }

// core_apiimpl.cppm
module core:impl;                      // 另一个 implementation partition
import :api;
import :detail;
namespace core { auto api() noexcept -> int { return detail::helper(); } }

// core.cppm
export module core;                    // primary interface / facade
export import :api;
export namespace core { auto from_primary() noexcept -> int; }

// core.cpp
module core;                          // primary 的非分区实现单元
import :detail;
namespace core { auto from_primary() noexcept -> int { return detail::helper() + 1; } }
```

按 detail、api、impl、primary interface、primary implementation 的顺序编译，
再把所有对象和 `main.cpp` 链接，exit 0。实现分区能被同模块的主接口实现、
另一实现分区导入；它不导出、不是外部可导入的 API。primary implementation
`module core;` 按 [module.unit]/8 隐式导入主接口，但不会隐式导入 `:detail`；
需显式 `import :detail;`。

探索阶段曾把 `export module core:api;` 和另一个 `module core:api;` 当成
“接口＋实现”两个文件。两个文件可分别编译，但链接得到：

```text
multiple definition of `initializer for module core:api'
```

这不是可用的接口／实现配对，违反了同一分区名只有一个声明的规则
（[module.unit]/3 一带；无需诊断的非法形式），不要据此判断“实现分区不能用”。
正确做法是在 `module core:impl;` 中实现 `:api` 的声明。

### 1.3 循环依赖与跨模块前向声明

[cycles/a.cppm](../probes/02-gcc-module-semantics/cycles/a.cppm) `import b;`，
[b.cppm](../probes/02-gcc-module-semantics/cycles/b.cppm) `import a;`。
直接编译 `a.cppm`：

```text
b: error: failed to read compiled module: No such file or directory
b: note: compiled module file is ‘gcm.cache/b.gcm’
b: note: imports must be built before being imported
```

单次同时给出两个文件也不能解决；GCC 先把另一方的 gcm 当作缺失输入，没有
将其作为“循环诊断”。标准 [module.import]/10 明确 TU 不得有指向自身的
interface dependency。GCC 手册也说明 import graph 是 DAG，必须先构建
被导入者。因此构建系统必须按接口依赖拓扑排序，或先拒绝环。

跨模块只写前向声明不可行：

```cpp
// b_fwd.cppm
export module b_fwd;
export namespace fwd { class Thing; auto read(const Thing&) noexcept -> int; }
```

[forward/a.cppm](../probes/02-gcc-module-semantics/forward/a.cppm) 的模块 `a`
定义了 `fwd::Thing`。同时 `import a; import b_fwd;` 后用 `fwd::Thing`
报：

```text
error: reference to ‘Thing’ is ambiguous
candidate 1: ‘class fwd::Thing@b_fwd’
candidate 2: ‘struct fwd::Thing@a’
```

`b_fwd` 的 `Thing` 是附着到 `b_fwd` 的另一个类，不是 `a` 的声明，不能补全。
正确做法是 B 的接口 `import a;`，在自己的导出函数签名里使用 `a` 的
`Thing`。见 [b_import.cppm](../probes/02-gcc-module-semantics/forward/b_import.cppm)
和 [b_import.cpp](../probes/02-gcc-module-semantics/forward/b_import.cpp)。

- consumer 只 `import b_import;`：可 `auto thing = fwd::make_thing();` 并传给
  `fwd::read(thing)`，exit 0；但不能显式写 `fwd::Thing`（报
  `Thing is not a member of fwd`）。
- consumer 同时 `import a; import b_import;`：显式 `fwd::Thing thing;` 正常。
- 说明“声明可达”不等于“名字可见”；需要命名或直接构造完整类型时，仍要
  导入定义它的模块/接口分区。把共享类型下沉到两边都 import 的更低层接口，
  不用跨模块前向声明破环；同一模块内部可以像普通 C++ 一样前向声明。

标准入口：[module.unit]、[module.import]、[module.reach]、[module.interface]。

## 2. `import std;` 的可见性与 `export import std;`

接口 [stdexp.cppm](../probes/02-gcc-module-semantics/reachability/stdexp.cppm)
只有非导出 `import std;`。导出函数涉及 `std::vector`、`std::string`、
`std::optional`、`std::expected`、`std::span`、`std::pair`、`std::array`、
`std::filesystem::path`、`std::chrono::steady_clock::time_point`；还导出带
vector/string 成员的 `Item`。

[use_auto.cpp](../probes/02-gcc-module-semantics/reachability/use_auto.cpp)
只 `import stdexp;`，不 `import std;`，实测通过：

- 返回类型用 `auto` 接住；
- `vector` 的 range-for、`size()`、`push_back()`、下标；
- `optional::value()`、`expected::value()`、`span::size()`／下标、
  `array` 下标；
- `path.filename().string()`，`chrono` 的
  `.time_since_epoch().count()` 链式调用；
- `auto [number, text] = stdexp::make_pair();` 结构化绑定。

但显式写类型失败：

```cpp
import stdexp;
std::vector<int> values = stdexp::make_vec();
// error: ‘vector’ is not a member of ‘std’
// note: ‘std::vector’ is defined in header ‘<vector>’
```

在 consumer 加 `import std;` 后显式名、这些默认比较等都恢复（正例见
[use_with_std.cpp](../probes/02-gcc-module-semantics/comparisons/use_with_std.cpp)）。
所以不是“std 类型不可用”，而是 **qualified name lookup 看不见 std 名字**；
[module.reach]/1 的 Note、/5–6 区分 reachable 与 visible-by-name。

`export import std;` 实测可用：

[exported.cppm](../probes/02-gcc-module-semantics/reachability/exported.cppm)
写 `export import std;`，consumer 只 `import exported;` 就能显式声明
`std::vector<int>`、`std::array<int, 2>`，链接运行 exit 0。这来自
[module.import] 的传递重导出语义。

**建议：不默认 `export import std;`。** 普通调用点只需要 auto／成员时不用
consumer 导入；需要显式 std 名字的 TU 自己 `import std;` 即可。全量重导出
会把整个 std 名字面扩大为每个 consumer 的可见接口，也可能放大下节
“import 后再文本 include 标准头”的冲突。确实想统一 reducer 的便捷性时，
可在明确的上层门面做一次，并有意识地接受其影响；它不是语言必需。

## 3. 模板、常量、默认比较、inline 与 ODR

### 3.1 都正常的部分

[values.cppm](../probes/02-gcc-module-semantics/values/values.cppm) 实测导出：
`using uz = std::size_t`、`enum class Kind`、`inline constexpr int ANSWER`、
`constexpr int CONST_ONLY`、`inline constexpr int RAW_TABLE[]`、
`inline constexpr std::array<int, 3> STD_TABLE`、别名模板 `Alias<T>`、
函数模板 `twice`、带 defaulted `==` 的类模板 `Box<N>`、嵌套 `Outer::inner`
和 `Outer::Mode`、inline 成员、默认比较、`noexcept` 函数。
[one.cpp](../probes/02-gcc-module-semantics/values/one.cpp)、
[two.cpp](../probes/02-gcc-module-semantics/values/two.cpp) 两 importer 加
[main.cpp](../probes/02-gcc-module-semantics/values/main.cpp) 链接运行 exit 0。

具体结论：

- 两 importer 中 `&ANSWER`、`&CONST_ONLY`、`RAW_TABLE` 首地址、
  `STD_TABLE.data()`、`&add` 地址相等；函数指针类型包含 `noexcept` 也匹配。
- `Box<2>` 的默认 `==`、成员 `.get()`、别名模板实例、嵌套别名／枚举均可用。
  **但 `main.cpp` 自己 `import std;`**；见下节，模板中的默认比较同样受限制。
- `export constexpr` 对象不写 `inline` 也通过（`CONST_ONLY`），不产生每个
  importer 一份内部对象。原因是模块接口 purview 的 const 名字不套用普通
  全局 const 的内部链接规则（[basic.link]/3.2）。现有代码保持
  `inline constexpr` 完全安全；不要求为模块去掉 inline。
- 模板的 `auto twice(T)` 跨 importer 正常隐式实例化；模板函数中的函数局部
  static 也共享（进一步见 3.3）。

`std::bit_cast` 也单独实测：
[bitcast.cppm](../probes/02-gcc-module-semantics/bitcast/bitcast.cppm) 导出
`inline constexpr` 函数和函数模板，内部调用 `std::bit_cast`。
consumer 只 `import bitcast;`，三个 `static_assert` 做常量求值，运行 exit 0。
因此当前 `problem.cpp` 一类 bit_cast 写法在模块接口／模板体中可用。

[basic.def.odr]/16 的多 TU 定义规则要求那些跨 TU 的定义不附着到命名模块；
模块接口中的 inline／模板实体是附着到模块的单一实体，importer 使用的是它，
不是在每个 consumer 重写一份定义。非 inline 导出函数／变量仍只能有一个
定义：放接口里声明，在实现单元定义一次。不要在多个模块接口重复定义同一
实体，也不要为“头文件式便利”把非 inline 定义塞进接口。

### 3.2 默认比较：GCC 16.2 的实际硬限制

接口 [beans.cppm](../probes/02-gcc-module-semantics/comparisons/beans.cppm)
先 `import std;`，再导出：

```cpp
struct Primitive { int x{}; auto operator==(const Primitive&) const -> bool = default; };
struct Arr { std::array<int,3> xs{}; auto operator==(const Arr&) const -> bool = default; };
struct Opt { std::optional<int> x{}; auto operator==(const Opt&) const -> bool = default; };
struct Str { std::string s{}; auto operator==(const Str&) const -> bool = default; };
struct LayoutLike {
    std::array<int,3> xs{};
    auto operator<=>(const LayoutLike&) const -> std::strong_ordering = default;
};
```

consumer **只** `import beans;` 时：

- `Primitive ==` 正常；`Str ==`（std::string 成员）及 provider 内
  `inline bool same_string(const Str&,...)` 正常；
- `Arr ==`／`Opt ==` 在 consumer 使用比较时：默认 `operator==` 被隐式删除，
  诊断里面是 `no match for ‘operator==’`，操作数
  `std::array<int, 3>` 或 `std::optional<int>`；
- `LayoutLike <=>` 同样隐式删除，找不到 `std::array` 的 `operator<=>`，
  并连带报 `std::strong_ordering` 不可见。

证据：[array 失败](../probes/02-gcc-module-semantics/comparisons/use_array_without_std.cpp)、
[optional 失败](../probes/02-gcc-module-semantics/comparisons/use_optional_without_std.cpp)、
[spaceship 失败](../probes/02-gcc-module-semantics/comparisons/use_layout_without_std.cpp)。
在 consumer 加 `import std;` 后 arr/optional/spaceship 全部通过
（[use_with_std.cpp](../probes/02-gcc-module-semantics/comparisons/use_with_std.cpp)）。

这不是“必须在接口写 inline”：已经 defaulted 的隐式定义不能靠 consumer
补 inline 修好；接口里默认写法的定义本身合法。看起来与
[module.context]/2 的隐式定义上下文包含类定义点（接口中已 import std）不一致，
但我们只确认了 **GCC 16.2 的行为**；Bugzilla 按 summary 搜索
`modules defaulted`、`modules operator`、`modules comparison` 等未找到匹配的
已确认 bug。先当作版本限制来工程设计，不要依赖未来会修。

对当前代码的影响很广：`errors.hpp` 的 `ErrorContext`/`CoreError`
（string/optional 字段）、`layout.hpp` 的 `Layout`（对 `std::array<KeyVal,30>`
默认 `<=>` 及诸多含 vector/optional 的返回类型）、`evaluation.hpp` 的
`Evaluation`（std::array/vector/optional）、`corpus.hpp` 和
`metric.hpp` 的条目／统计类型等都可能被测试或调用方以 `==`/`<=>` 使用。
只要比较发生在**没有导入 std 的 TU**，就可能在首次实例化处失败，即使该类型
定义所在接口已 `import std;`。

可行规避，按推荐顺序：

1. **所有比较这些领域类型的 consumer TU 自己 `import std;`**。这是最小、
   最一致的策略，也符合它们大概率会显式用 std 断言的实际。测试中顺序是
   `#include <doctest.h>` → `import std;` → `import` 项目模块（见第 5 节）。
2. 接口自己定义显式 `operator==`／`<=>`，把 std 比较名字解析留在 provider
   的 TU 内；[Explicit](../probes/02-gcc-module-semantics/comparisons/beans.cppm)
   对 vector/string 的手写 `==` consumer 只 import beans 就能用。
3. provider 导出非默认的比较 helper，在 provider 内完成 `a == b`：
   [helpers.cppm](../probes/02-gcc-module-semantics/comparisons/helpers.cppm)
   的 `same` 对 vector/string `Item` 工作，consumer 只 import helpers。
4. `export import std;` 也可让默认比较可用（第 2 节实测），代价是把整个 std
   暴露给每个 consumer；不推荐作为唯一修复。

### 3.3 MinGW 已知 bug：非模板导出的 inline 函数中的局部 static

[inline-local/counter.cppm](../probes/02-gcc-module-semantics/inline-local/counter.cppm)：

```cpp
export module counter;
export namespace counter {
inline auto next() noexcept -> int { static int calls = 0; return ++calls; }
}
```

两个 importer 都调用 `counter::next()`，对象文件均可编译，但链接 exit 1：

```text
two.obj: two.cpp:(.bss+0x0): multiple definition of `counter::next@counter()::calls'
one.obj: one.cpp:(.bss+0x0): first defined here
```

这是 [GCC Bug 125301](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=125301)：
`[modules] [MinGW] Multiple definition linker error for local static variables
in exported inline functions`。bug 报告的是 GCC 16.1 WinLibs；本机 16.2 MinGW
也复现；抓取时状态 UNCONFIRMED。评论还指出它会通过 libstdc++ 内部同类函数
导致 MinGW 的 `std::println` 链接问题。

对照的模板版本
[inline-local-template/counter.cppm](../probes/02-gcc-module-semantics/inline-local-template/counter.cppm)
（`template<typename T> inline auto next()` 内同一个函数局部 `static`）
两 importer 链接运行 exit 0，先 1 后 2，状态确实共享。因此不要泛化成
“所有 static 不行”：**避免在导出的非模板 inline 函数体内写函数局部 static**。
当前核心头文件中暂未发现这种模式（前面的 `std::span` 探针特意改成命名空间
inline 数据，避开这个无关 bug）；以后若 `std::println`、singleton accessor
或带 cache 的 inline helper 进接口，要查此处。需要本地状态就放实现单元的
非 inline 函数里；模板可保持原样但每处仍要实际链接验证。

## 4. 实现单元、私有 helper 与内部共享的设计选项

### 4.1 正确语法及可见性

[implementation/ids.cppm](../probes/02-gcc-module-semantics/implementation/ids.cppm)
在接口中写了**非导出**声明 `int interface_hidden() noexcept;`，导出的 inline
`inline_via_interface_hidden()` 调用它。定义在
[ids_impl.cpp](../probes/02-gcc-module-semantics/implementation/ids_impl.cpp)：
`module ids;` 非分区实现单元，里面放匿名命名空间 helper 和 `static` helper，
导出的非 inline `via_anon()`／`via_static()` 调用它们。全部编译、链接、运行
exit 0。consumer 能调用导出的 wrapper，但直接写 `ids::interface_hidden()`
不可见（未导出）。

规则与反例：

- **inline 导出函数体只能看见其所在接口 TU 中声明过的名字**。如果只在 `.cpp`
  定义 `defined_only_in_impl()`，接口没有声明，编译接口立刻报
  `‘defined_only_in_impl’ was not declared in this scope`，见
  [bad-undeclared.cppm](../probes/02-gcc-module-semantics/implementation/bad-undeclared.cppm)。
  先在接口非导出声明、再在实现单元定义，就足够导出 inline 体使用和链接。
- 导出的 inline 函数体不能 name 匿名命名空间的本地 helper：错误
  `‘int call()’ exposes TU-local entity ... declared with internal linkage`，见
  [bad-anonymous-exposure.cppm](../probes/02-gcc-module-semantics/implementation/bad-anonymous-exposure.cppm)。
  匿名命名空间／`static` helper 可存在于实现单元 `.cpp` 中用于非 inline
  导出实现的内部工作，但不要出现在接口或 inline 可见依赖里。
- 主实现单元语法是 `module M;`；实现分区是 `module M:name;`，没有 `export`，
  由同模块单元 `import :name;`。导出声明放 interface（primary 或 interface
  partition），定义放 primary implementation 或另一个 implementation
  partition。不要把实现单元当接口单独给外部 import。

### 4.2 GCC 对实现分区定义的已知宽松

GCC 16.2 手册（[C++ Modules](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/C_002b_002b-Modules.html)）
列出的已知缺失之一：

> Partition definition visibility rules ... Entities may be defined in
> implementation partitions, and those definitions are not available outside of
> the module. This is not implemented, and the definitions are available to
> extra-module use.

探针 [partition-visibility](../probes/02-gcc-module-semantics/partition-visibility/leak.cppm)
让主接口 `import :detail;`，导出的 inline `call()` 调用只在实现分区定义、
没有接口声明的 `detail::helper()`。GCC 16.2 竟然编译链接运行 exit 0。
**不要把它当设计依据**：标准不要求外部可见，GCC 手册说这是缺的功能。
导出的 inline／模板体若需要 helper，优先把声明放接口（可不导出），或把
helper 直接放接口单元；实现分区只给“不会被 importer 实例化的实现代码”用。

### 4.3 `_splitmix64`、raw cost kernels 等如何共享

推荐决策顺序：

1. 如果各用途都在同一个顶层模块（例如 `clubmoss.core`）下，建一个
   **implementation partition** `module clubmoss.core:detail;`（或无 export
   的内部 interface partition 由主接口不重导出）。多个实现单元 `import :detail`。
   这是最贴近“私有 helper”的机制，不污染外部名字。注意 4.2：只用于实现单元
   的非 inline 导出函数，不要依赖 importer 能看到它们的定义。
2. 只在单一实现文件用的小 helper：直接并入该 `.cpp` 或匿名的命名空间；
   不必为每个旧 `_foo.hpp` 都造模块。
3. 必须被导出的 inline／模板体使用：在 interface 中声明（可以不 export），
   定义可在接口体或实现在线（模板／inline 需定义对 importer 可用）；或者
   设计成 provider 内的非 inline helper。不要把匿名 namespace helper 塞进
   inline 体。
4. 确实跨顶层模块：只能把一份共享接口模块（例如 `clubmoss.detail`）作为
   公共模块导出，或重构为同一顶层模块的 part。仅写
   `namespace clubmoss::detail` 没有访问控制作用；它仍是导出的公共名字。
   每个导出名都会进入 API，多个模块导出同一 fully-qualified helper 可能
   冲突；不要装作 `detail` 自动私有。

以当前代码看：`SplitMix64`／`mix64`／常量只在 calibration/search 等
实现文件使用，raw cost kernels 也只被 core 实现调用，`layout_rejection`
只是实现期 helper。它们天然适合实现分区／实现单元，无需出现在核心公共
接口。不要为了保留旧 `_foo.hpp` 而把它们文本 include 进多个模块 purview；
那还会产生多条模块附着定义的问题。

## 5. Windows 头、宏、GMF 与 doctest

### 5.1 `<windows.h>`：可用写法和两个坑

正例见 [windows/winapi.cppm](../probes/02-gcc-module-semantics/windows/winapi.cppm)：

```cpp
module;
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
export module winapi;
export namespace winapi {
inline auto process_id() noexcept -> unsigned long {
    return static_cast<unsigned long>(GetCurrentProcessId());
}
inline auto mb_ok_value() noexcept -> int { return MB_OK; }
}
```

接口编译 exit 0；只 `import winapi;` 的 consumer 可调用两个函数并运行。
consumer 同时 `#include <windows.h>` 后 import 也正常，Win32 `DWORD` 等来自
GMF 的全局模块声明。

**宏不随 import 导出**：consumer 只 import winapi 时，在 import 后测试
`#ifdef MB_OK`、`#ifdef NOMINMAX` 都未定义（若泄漏会在预处理阶段 `#error`，
见 [use_without_header.cpp](../probes/02-gcc-module-semantics/windows/use_without_header.cpp)）。
所以 `NOMINMAX` 必须在每个实际 include `<windows.h>` 的 TU、且在该 include
之前自己定义；不能靠导入某个配置模块“传宏”。宏只在展开到的那个 TU 生效，
模块里的 `NOMINMAX` 不会保护测试 TU 之后 `#include <windows.h>` 的 `min/max`。
需要 Win32 名字的 consumer 自己 include 头或用自己导出的包装类型，别期望
`import winapi` 可见 `DWORD`。

**不要放 purview**：[winapi_purview.cppm](../probes/02-gcc-module-semantics/windows/winapi_purview.cppm)
把 include 放 `export module` 后，编译 exit 1，大量
`declaration of ‘struct IUnknown’ in global module conflicts with previous
declaration in module ‘winapi_purview’`。Windows 头不是模块 purview 的普通
文本声明集合。

**同 TU 加 `import std;` 的 MinGW 特殊坑**：以下探索版本（就是
[winimpl_bad.cpp](../probes/02-gcc-module-semantics/windows/winimpl_bad.cpp)，
先有接口 gcm 再编译）失败：

```cpp
module;
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
module winimpl_bad;
import std;
```

诊断核心：

```text
error: imported declaration ‘constexpr bool std::__is_constant_evaluated()’
has different language linkage
... from bits/c++config.h, via mm_malloc.h, x86intrin.h, winnt.h:1703, windows.h:69
```

原因是 MinGW 的 `winnt.h` 在 `extern "C" { #include <x86intrin.h> }` 中拉入
`mm_malloc.h → stdlib.h → cstdlib`，把若干 std 头声明成 C language linkage；
随后导入的 std 模块声明是 C++ linkage。经验证的本机规避：在 GMF 中
**先 include `<cstdlib>`，再 include `<windows.h>`**，然后才 `module ...;`
和 `import std;`。成功探针：
[winmix.cppm](../probes/02-gcc-module-semantics/windows/winmix.cppm)（接口中
inline 函数用 `std::vector` 和 Win32 API）与
[winimpl_good.cpp](../probes/02-gcc-module-semantics/windows/winimpl_good.cpp)
（实现单元）。两者都编译、链接、运行 exit 0。这个规避依赖本机 MinGW 头
包含链和 GCC 16.2；结构上更稳的是把 Win32 调用隔离到**不 import std 的
实现单元/分区**，向 import std 的其余实现暴露普通 C++ 包装函数。
当前 `writer.cpp`／`main.cpp` 同时用 chrono/filesystem 与 Windows API，
迁移时会正面遇到这一点；公共 `report.hpp` 暴露 `std::filesystem` 等类型，
Win32 类型应继续只在实现里。

`<cstdlib>` 不是万能“混头许可”：任意第三方旧头在 GMF 中是否与 `import std;`
冲突，取决于头内部如何 include；上面的 `legacy.hpp` 只 include
`<string>/<vector>` 时 GMF＋import std 正常。C／Win32 头放 GMF 总体是对路，
但像 windows 这种 extern "C" 包 C++ 头的要按这个实例验证。

### 5.2 doctest：普通 TU、顺序和模块内部

2.4.12 头（`DOCTEST_CONFIG_USE_STD_HEADERS`，项目现有配置）：

1. **先 `#include <doctest.h>`，再 import 使用 std 的项目模块：可用**。
   [include_first.cpp](../probes/02-gcc-module-semantics/doctest/include_first.cpp)
   定义 `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` 后 include，接着
   `import math;`（math 接口 import std），`TEST_CASE { CHECK_EQ(math::add(...)) }`
   编译链接运行，doctest 输出 1 passed。链接命令加 `-O2`（原因见末尾旁证）。
2. **先 import 使用 std 的模块，再 include `<doctest.h>`：GCC 16.2 拒绝**。
   [import_first.cpp](../probes/02-gcc-module-semantics/doctest/import_first.cpp)
   中 doctest 自身包含 `<cstddef>` 等头，与先前经 math 可达的 std 模块声明
   冲突，首错是 `conflicting declaration of template std::__byte_operand`。
   即使 math 只是非导出 `import std;` 也会触发；不是只有 `export import std;`
   才有影响。GCC 手册“Textual merging of reachable GM entities”明确说反向
   文本重定义未实现、会报 redefinition error。
3. 先 import **完全不 import std 的普通模块**，再 include doctest 是可用
   对照：[plain.cppm](../probes/02-gcc-module-semantics/doctest/plain.cppm) +
   [import_then_include_plain.cpp](../probes/02-gcc-module-semantics/doctest/import_then_include_plain.cpp)
   链接通过。因此不要说得太宽；规则应是“只要此前 import 的可达图把 std
   声明带入，就不要再文本 include 这些 std 头”，而项目模块几乎都会 import
   std。最稳妥的项目规范仍是 doctest 永远最先 include。
4. **不要把 doctest 放 purview**。在 `export module ...;` 后
   `#include <doctest.h>`（[testmod_purview.cppm](../probes/02-gcc-module-semantics/doctest/testmod_purview.cppm)）
   报 `class std::type_info is declared in global module and conflicts with
   previous declaration in module testmod_purview` 等，exit 1。
5. **放 GMF 能编译，但无用且不推荐当生产接口**。
   [testmod_gmf.cppm](../probes/02-gcc-module-semantics/doctest/testmod_gmf.cppm)
   `module; #include <doctest.h> export module ...;` 编译成功，可导出内部
   调用 `doctest::Approx` 的函数。但 importer 只 import 时 `TEST_CASE`／
   `CHECK` 是未定义宏，预处理后即语法错误
   （[gmf_no_include.cpp](../probes/02-gcc-module-semantics/doctest/gmf_no_include.cpp)）。
   consumer 自己再 include doctest 并链接 module object 后可用；也就是 GMF
   没省掉 consumer 的 include，还把配置宏／实现耦合进模块。测试用例还是放
   普通非模块 `test_*.cpp`。
6. 实现单元 GMF 也可以 include doctest 并在函数里用
   `doctest::Approx`（[testimpl.cpp](../probes/02-gcc-module-semantics/doctest/testimpl.cpp)），
   但调用其非纯 inline API 仍需某个普通 TU 提供
   `DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` 的实现；只在 consumer 正常测试 main
   链接时完整通过。没有必要这样做，尤其不要把测试器／main 移进生产模块。

当前测试代码第一个 include 本来就是 `<doctest.h>`，迁移时保持这个顺序即可：
`#include <doctest.h>` → `import std;` → `import` 项目模块 → 测试代码。
不要在文件顶部改成 import 集合后再 include doctest。

## 6. 旧头文件、GMF 与 purview 的迁移策略

### 6.1 正例：GMF 桥接保留全局模块旧类型

[legacy.hpp](../probes/02-gcc-module-semantics/legacy/legacy.hpp) 目前包含
`<string>/<vector>` 并定义 `legacy::Record`（有默认 `==`）。
[bridge.cppm](../probes/02-gcc-module-semantics/legacy/bridge.cppm)：

```cpp
module;
#include "legacy.hpp"
export module legacy_bridge;
import std;
export namespace legacy_bridge {
inline auto record_count(const legacy::Record& record) -> std::size_t {
    return record.values.size();
}
inline auto make_record() -> legacy::Record { return legacy::Record{{1, 2}, "x"}; }
}
```

实测：

- `import legacy_bridge;` 的 [auto_only.cpp](../probes/02-gcc-module-semantics/legacy/auto_only.cpp)
  可接住返回值、调 `record_count`、运行 exit 0。不需要先知道
  `legacy::Record` 这个名字。
- [both.cpp](../probes/02-gcc-module-semantics/legacy/both.cpp) 先
  `#include "legacy.hpp"` 再 import 桥接模块，用全局 `legacy::Record` 接
  `make_record()`，`record == copy` 也通过并运行。两份 TU 的 GMF include 在
  各自 TU 解析；include guard 不跨 TU，声明都附着全局模块，是同一个实体。
- 只 import 桥接模块而**不** include 旧头的
  [use_name_without_header.cpp](../probes/02-gcc-module-semantics/legacy/use_name_without_header.cpp)
  报 `‘legacy’ was not declared`。GMF 声明不是导出的名字；宏也不导出。

标准依据：[module.global.frag]/1 说 GMF 用来提供附着全局模块、在该模块单元内
可用的声明；/3 规定 GMF 中不从本 TU 任何声明 decl-reachable 的声明会被
discarded。后者意味着桥接接口只用旧头的部分类型时，不必假定整份头都进 BMI，
但也不要依赖“包含过就会导出”。

### 6.2 反例：purview 文本 include 把旧声明附着到命名模块

把 [plain.hpp](../probes/02-gcc-module-semantics/legacy/plain.hpp)（仅有
`legacy::Plain`）放到 `export module bridge_purview;` 之后：

```cpp
export module bridge_purview;
#include "plain.hpp"
export auto read_plain(const legacy::Plain& value) noexcept -> int;
```

接口和实现单元本身能编译，但仍有全局 `#include "plain.hpp"` 的 consumer
[use_purview.cpp](../probes/02-gcc-module-semantics/legacy/use_purview.cpp)
被拒绝：

```text
error: invalid initialization of reference of type
‘const legacy::Plain@bridge_purview&’ from expression of type ‘legacy::Plain’
```

即 `legacy::Plain` 已附着 `bridge_purview`，与全局模块头中的同名类型不是
一个实体。头里只有 namespace/普通类时接口可能看似编译通过，但 consumer
的旧 include 就会撞类型；若旧头包含 `std::string`／`std::vector`，对
[legacy.hpp](../probes/02-gcc-module-semantics/legacy/legacy.hpp) 的
purview include 直接产生大量 `std::_Index_tuple` 等冲突，见
[bridge_purview_std.cppm](../probes/02-gcc-module-semantics/legacy/bridge_purview_std.cppm)。

探索时仅含 `inline` 包装函数的 purview 版本曾意外编译通过并运行；它不能
证明类型兼容——同一头换成非 inline 导出签名就明确报上面的不同类型。
不要依据 inline 的偶然通过选择 purview include。

### 6.3 可用于渐进的规则

1. 对尚未迁移的旧声明头，把 `#include "旧头"` 放桥接模块的 **GMF**，桥接模块
   只导出新的包装函数或新类型；旧头里的类型仍是全局模块实体。旧 consumer
   继续像以前一样 include 旧头，同时可以开始 import 桥接。
2. 不导出旧头全部名字，更不要把旧头放 purview；模块不自动“整理”全局头。
   若新接口签名要命名旧类型，每个需要该名字的模块自己的 GMF include 同一
   旧头，直到该类型被迁移到共享的新模块接口。
3. 迁移顺序从下层纯值类型（types/types.hpp 一类）开始，再让调用方只依赖
   新模块声明；一旦该类型的旧头消费者都迁走，桥接模块可去掉 GMF include。
4. 宏永远不能通过 import 传递；旧头中的配置宏在新模块 TU 中要本地定义或
   改成常量／函数。旧函数式宏若被调用点依赖，短期仍只能文本 include 旧头。
5. 不要在新模块 purview 中以“先用还旧头，以后再拆”为名 include 带 std 头
   的旧头：这不是技术债，而是立即冲突或不可见的类型附着。

## 7. GCC 16.2 已知问题／限制核对

### 7.1 已复现、会影响本项目的

| 项 | 现象 | 处理 |
|---|---|---|
| 非模板 exported inline 局部 static（MinGW） | 多 importer 链接 `multiple definition`；GCC PR125301，16.2 复现 | 局部 static 移实现单元非 inline 函数；模板版实测可合并，但不能推广 |
| 默认比较依赖 consumer 看到 std | 接口 import std 不足；consumer 对 std::array/optional 的 defaulted ==／array 的 <=> 失败 | consumer `import std;`；或显式比较／provider helper／`export import std;` |
| Windows 头与 std 模块同 TU | MinGW extern "C" 拉 std 头 → `std::__is_constant_evaluated` language linkage conflict | GMF 中先 `<cstdlib>` 再 `<windows.h>`，再模块和 import std；或隔离 Win32 实现 |
| import 后文本 include doctest／std 头 | std 声明重定义，`std::__byte_operand` 等冲突；GCC 手册明确反向文本合并未实现 | doctest 先 include；普通 TU 中 include 标准头也应在 import std 前；不要 purview include |
| 实现分区定义可见性规则缺失 | GCC 甚至接受 exported inline 调用仅实现分区定义的 helper | 只作已知宽松；inline/template 依赖放接口可见声明 |

### 7.2 GCC 手册列出的其他边界

- Private module fragment：手册说能识别但报错；本票未使用，也不建议把
  `module :private;` 设计进第一版。
- “Textual merging of reachable GM entities”反向重定义（上面 doctest）。
- 手册整体声明 G++ modules support 不完整；不能用标准推理替代本机实测。

### 7.3 没发现额外问题的正例

分区、重导出、导出 `std::expected`/`std::span`/vector/string/optional/path/
chrono、模板、别名模板、嵌套别名／枚举、`inline constexpr` 标量／原始数组／
std::array、inline 成员、defaulted comparisons of primitive/string members、
匹配的 `noexcept` 函数／函数指针、`std::bit_cast`、`export import std;` 的
正例均编译运行通过（见上述对应 probe）。这不等同于“这些特性的所有组合都
无 bug”；本表限定实际测试到的用法。

### 7.4 范围外但会干扰测试迁移的工具链旁证

直接用本机 GCC 16.2、`-std=c++26`、**不加 `-fmodules`** 的最小程序：

```cpp
#include <stdexcept>
auto main() -> int {
    std::logic_error e("x");
    auto copy_of_e = e;
    return copy_of_e.what()[0] == 'x' ? 0 : 1;
}
```

`g++ -std=c++26 file.cpp -o test.exe` 在未优化链接时出现
`libstdc++.a(cow-stdexcept.o): multiple definition of
std::logic_error::logic_error(std::logic_error const&)`。所以这是 libstdc++
头与预编译静态库的 C++26 问题，不是模块 bug；普通 include doctest 的
`doctest_only.cpp` 也同样触发。`-O2` 下这些最小程序和 include-first 的
doctest 探针都链接运行成功。请 ticket 01 核对实际 Xmake debug／release
测试链接参数；不要把 debug 下的此错误归因于 modules 或此票方案。

## 8. 保持 legacy 名称迁移核心类型时的注意点

- 模块名不改变作用域。导出仍是：

  ```cpp
  export module clubmoss.core:types; // 示例名，由 03 决定
  import std;
  export namespace clubmoss {
  using uz = std::size_t;
  using fp = double;
  inline constexpr int KEY_COUNT = 30;
  enum class Language { /* 原枚举项原样 */ };
  struct KeyVal { /* ... */ };
  struct Pair { /* ... */ };
  struct Bigram { /* ... */ };
  struct Trigram { /* ... */ };
  }
  ```

  调用者仍写 `clubmoss::Pair`、`clubmoss::uz`、`clubmoss::fp` 和原有枚举项，
  不会自动变成模块名限定的名字。多个接口分区可以重开同一个
  `namespace clubmoss`，实体合并按普通 C++ 规则；每个实体只在一处定义。
- 类型别名、别名模板、嵌套别名、枚举及 enumerator 已实测能随接口导出；
  `uz`／`fp` 不需要改成类或隐藏。scoped／unscoped enum 的 legacy 拼写要保留，
  不因模块改写 API。
- `inline constexpr` 的 `KEY_COUNT`、原始数组及 `std::array` 静态表是安全的
  单实例；保持 inline，地址跨 importer 相同。若搬进实现单元则 importer
  无法常量求值；公共常量仍应在导出接口中。
- **默认比较是迁移核心类型最大的语义坑**：`Pair`/`Bigram`/`Trigram` 的
  现有默认比较若只涉及项目标量成员，实测同类 primitive 比较正常；一旦类
  成员落到 std::array/optional（以及探索中同类 vector），consumer 比较就要
  先见 std。不要逐个类型猜，迁移完成后对每个被 `==`／`<=>` odr-use 的
  consumer TU 运行编译；统一在这些 TU `import std;` 是最省事可靠的做法。
- 旧核心类型目前都在 `namespace clubmoss`；不要为每个头机械建立外部
  `namespace` 或把类型改成嵌套于同名类。模块名、命名空间名、文件名是三个
  独立层次。保持 legacy 名称可让这次重构只改变声明的位置／编译方式，不改变
  调用方拼写与值语义。

## 主要来源

- C++ working draft：[module.unit](https://eel.is/c++draft/module.unit)、
  [module.interface](https://eel.is/c++draft/module.interface)、
  [module.import](https://eel.is/c++draft/module.import)、
  [module.reach](https://eel.is/c++draft/module.reach)、
  [module.context](https://eel.is/c++draft/module.context)、
  [module.global.frag](https://eel.is/c++draft/module.global.frag)、
  [basic.def.odr](https://eel.is/c++draft/basic.def.odr)、
  [basic.link](https://eel.is/c++draft/basic.link)。
- GCC 16.2 官方手册：
  [C++ Modules](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/C_002b_002b-Modules.html)。
- GCC Bugzilla：
  [PR125301 — MinGW local static in exported inline function](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=125301)。
  默认比较问题未在 Bugzilla summary 搜索中命中对应报告；这里只记录实测。
- 全部可复现代码和断言：
  [`probes/02-gcc-module-semantics`](../probes/02-gcc-module-semantics/README.md)。
