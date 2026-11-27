# SOFA 坐标契约：类型/单位声明、听者朝向、接收器布局与归一化能力边界

本文只依据本仓库源码（libmysofa 1.3.5，分支 `task/153`）与仓库自带的 `tests/` 资料写成。
所有结论都标注了可复查的 `文件:行`，所有数值都由文末附录的脚本可复算。

**一句话结论**：libmysofa 提供的 `mysofa_tocartesian()` / `mysofa_tospherical()` 只是
**同一坐标系内的表示转换**（cartesian ↔ spherical），不是**坐标系变换**。它不读 `Units`、
不使用 `ListenerPosition` / `ListenerView` / `ListenerUp` 去搬移或旋转源坐标、不做轴序或手性
重定义、不做单位缩放、不重排双耳通道。因此对"把不同测量工具导出的 SOFA 统一到听者坐标系"
这一目标，**现有坐标转换不足**；`mysofa_check()` 的接受性判据只覆盖一部分结构约束，
并且对接收器布局的检查是按 `R,C,I` 写死的，在 `R,C,M` 布局下形同虚设。

---

## 1. 源码事实：坐标相关代码路径

| 位置 | 行为 | 责任层次 |
|---|---|---|
| `src/hrtf/check.c:54-58` | 强制 `Conventions=SOFA`、`SOFAConventions=SimpleFreeFieldHRIR`、`DataType=FIR` | 格式限制 |
| `src/hrtf/check.c:66-68` | 强制 `C=3, I=1, E=1, R=2, M>0` | 格式限制 |
| `src/hrtf/check.c:72-91` | 若存在 `ListenerView`：`DIMENSION_LIST` 必须是 `I,C` 或 `M,C`；`Type=cartesian` 时每个三元组必须等于 `(1,0,0)`，`Type=spherical` 时必须等于 `(0,0,1)`（即 φ=0°,θ=0°,r=1，对应 +X）；其它 Type 返回 `MYSOFA_INVALID_COORDINATE_TYPE` | 格式限制 |
| `src/hrtf/check.c:93-112` | 对 `ListenerUp` / `ListenerPosition` 的检查整段被 `#if 0` 关掉（死代码） | **缺口** |
| `src/hrtf/check.c:114-125` | `EmitterPosition` 必须是 `E,C,I` 或 `E,C,M`，且数值全为 `(0,0,0)` | 格式限制 |
| `src/hrtf/check.c:139-157` | `ReceiverPosition` 只接受 `R,C,I` / `R,C,M`；`R,C,M` 要求逐 (r,c) 在 M 上近似相等（`fequals`，容差 1e-5 m） | 格式限制（有缺陷） |
| `src/hrtf/check.c:159-160` | `ReceiverPosition.Type` 必须是 `cartesian` | 格式限制 |
| `src/hrtf/check.c:162-172` | 用**固定下标** `values[0..5]` 检查"头部几何"：\|x\|<0.02、\|z\|<0.02、\|y0+y1\|<0.02 | 格式限制（错位） |
| `src/hrtf/check.c:173-202` | 若 `values[1] < 0`，只对 `APIName="ARI SOFA API for Matlab/Octave"` 且版本 ≤1.1.0 放行（仅打印警告） | 格式限制（历史兼容） |
| `src/hrtf/check.c:205-207` | `SourcePosition` 必须是 `M,C` | 格式限制 |
| `src/hrtf/check.c:127-137` | `Data.Delay` 的 `DIMENSION_LIST` 只能是 `I,R`/`M,R`；`Data.SamplingRate` 只能是 `I` | 格式限制 |
| `src/hrtf/reader.c:188-196` | 所有数值变量必须是 64 bit double，读取后一律降为 `float` | 格式限制 |
| `src/hrtf/reader.c:338-341` | 维度必须齐全（`dimensionflags==0x3f`）且 `I==1, C==3` | 格式限制 |
| `src/hrtf/spherical.c:8-15` | `tospherical`：仅当 `Type=cartesian` 才转换，并把 `Units` 改写为 `"degree, degree, meter"` | 表示转换 + 单位**贴标签** |
| `src/hrtf/spherical.c:26-33` | `tocartesian`：仅当 `Type=spherical` 才转换，并把 `Units` 改写为 `"meter"` | 表示转换 + 单位**贴标签** |
| `src/hrtf/tools.c:61-74` | `mysofa_c2s`：φ=atan2(y,x)→[0,360)，θ=atan2(z,√(x²+y²))→[−90,90]，r=‖x‖ | 表示转换 |
| `src/hrtf/tools.c:76-85` | `mysofa_s2c`：φ、θ 以**度**解释 | 表示转换（单位写死） |
| `src/hrtf/tools.c:87-102` | 批量转换按**扁平三元组步长 3** 遍历，隐含 `C` 是最内层维 | 表示转换（布局假设） |
| `src/hrtf/lookup.c:26-27` | `mysofa_lookup_init` 要求 `SourcePosition.Type=cartesian`，否则返回 NULL | 格式限制 |
| `src/hrtf/lookup.c:101-112` | `mysofa_lookup` 就地改写调用者的查询向量，把半径钳到测量球壳 | 表示副作用 |
| `src/hrtf/easy.c:39-43` | `mysofa_open*` 先 `mysofa_check` | 管线 |
| `src/hrtf/easy.c:59` | 然后 `mysofa_tocartesian` | 管线 |
| `src/hrtf/easy.c:61-65` | 再要求 `SourcePosition.elements == C*M` | 格式限制（仅在 open 内） |
| `src/hrtf/easy.c:67-72` | 再 `mysofa_lookup_init`，失败返回 `MYSOFA_INTERNAL_ERROR` | 管线 |
| `src/hrtf/easy.c:173-174` | `Data.Delay` 值 **按秒** 乘以采样率得到样点 | 单位约定（未声明） |
| `src/hrtf/interpolate.c:28-34` | 直接解引用 `DataDelay.values[...]`，无空指针保护 | **缺口** |
| `src/hrtf/loudness.c:24-46` | 在 spherical 域用 `min(φ+θ)` 猜"正前方"，再对 IR 逐文件归一 | 归一化（依赖源坐标表示） |
| `src/hrtf/resample.c:80-82` | 重采样时把 `Data.Delay` 乘以比例因子（保持"秒"语义） | 单位约定 |
| `README.md:163-167` | 明确写下 SOFA 坐标系：+X 为听者朝向，+Y 为左侧，+Z 向上；φ/θ 以度为单位 | 语义依据 |

---

## 2. 坐标描述的物理意义（判据的出发点）

### 2.1 两个帧，不是一个帧

SOFA/AES69 的数据模型里同时存在：

* **听者坐标系（listener frame）**：原点在听者，+X = 正前方（`ListenerView`），
  +Z = 头顶（`ListenerUp`），+Y = 左侧（右手系由此确定）。`ReceiverPosition`
  描述双耳在**这个帧**中的位置（典型值 `(0, ±0.09, 0)`）。
* **房间/全局坐标系（global frame）**：`SourcePosition`、`ListenerPosition` 描述
  声源与听者在同一全局帧中的位置。`ListenerPosition` 给出听者原点在全局帧中的位置，
  `ListenerView`/`ListenerUp` 给出听者帧相对全局帧的朝向。

因此"把源统一到听者坐标系"在数学上必须是
`p_listener = R(View,Up)ᵀ · (p_global − ListenerPosition)`。
`ReceiverPosition` 与 `Data.IR` 已经位于听者帧，**不应**再被这个变换作用。

仓库 README（`README.md:163-167`）只陈述了帧的轴向定义，没有陈述帧间变换；
libmysofa 代码里也**没有任何一处**执行上式（见 §5 缺口 C2–C4）。

### 2.2 表示与坐标系是两件不同的事

球坐标三元组 `(φ, θ, r)` 与笛卡尔三元组 `(x,y,z)` 是**同一帧**内同一位置的两种写法：

```
x = r·cosθ·cosφ ,  y = r·cosθ·sinφ ,  z = r·sinθ
φ = atan2(y,x) ∈ [0°,360°) ,  θ = atan2(z,√(x²+y²)) ∈ [−90°,90°] ,  r = ‖(x,y,z)‖
```

`mysofa_c2s` / `mysofa_s2c`（`tools.c:61-85`）严格实现了上式。也就是说
`mysofa_tocartesian()` 做的是**表示转换**：数值变了、`Type`/`Units` 字符串变了，
但位置（以及帧）没变。这与"换一个坐标系"有本质区别：后者会改变每个位置的数值
所指向的物理点之间的关系（例如把 +Y 定义改为 −Y，或把原点移到 `ListenerPosition`）。

由此得到两条判据：

* **J1（表示正确性）**：`c2s(s2c(p)) = p`（r>0），且 `az ∈ [0,360)`、`θ ∈ [−90,90]`。
  已实测：`s2c(450°,100°,1) = (0.0000, −0.1736, 0.9848)`，再 `c2s` 得
  `(270.0000°, 80.0000°, 1.0000)`——非规范输入被**静默折叠**，不会被拒绝。
  （`450°` 折叠为 `90°`，`θ=100°` 折叠为 `80°` 且方位翻到对面。）
* **J2（表示不改变物理）**：转换前后，`|p_i − p_j|` 对任意两点的距离不变（刚体）。

### 2.3 方向向量不是位置

`ListenerView` / `ListenerUp` 是**方向**（单位向量），不是位置。
可是 `mysofa_tospherical` 不加区分地对它们调用同一个转换，并把 `Units` 改写为
`"degree, degree, meter"`（`spherical.c:12`）；`mysofa_tocartesian` 则写成
`"meter"`（`spherical.c:30`）。于是一个单位方向 `(1,0,0)` 会被标成"1 米"。
这在物理语义上是错的：方向的可表示形式只有 (方位, 仰角) 二元组，半径恒为 1，
且 `r` 分量对方向无意义。**表示转换的责任颗粒度应当是"位置型数组"与"方向型数组"分开**，
当前代码没有做这个区分。

### 2.4 单位

`Units` 在 SOFA 中是**信息性属性**，数值必须已经以该单位给出。仓库自带的 16 份双耳资料里
同时出现 `meter` 与 `metre`，两种写法都合法。

libmysofa **从不读取 `Units` 做任何缩放**：`grep -n Units src` 只命中
`spherical.c:12,30` 两处**字符串改写**。后果：

* 声明为厘米的文件被当作米处理：实测把接收器写成 `y=±9`（厘米）后 `mysofa_check` 返回 0，
  `lookup` 的测量半径直接变成 100（把 100 cm 当成 100 m）；源在 100 cm 处的文件经
  `tocartesian` 后得到 `SourcePosition=(0,100,0)`（"100 米"）。注意两处的 `Units` 结局不同：
  源是 spherical 才会被转换，因此其 `Units` 被改写成 `"meter"`；
  接收器本来就是 cartesian，`tocartesian` 不改它，`Units` 仍是 `"centimeter"`，
  但数值已被当作米使用——**标签与数值就此不一致，且没有任何东西会发现**。
* 声明为弧度的文件被当作度处理：`az=π/2` 被解释成 `1.5708°`，坐标 `(0.9996,0.0274,0)`
  与正确值 `(0,1,0)` 相差约 1.57°。
* `Data.Delay` 在所有自带资料里都没有 `Units`，而 `easy.c:173-174` 固定按**秒**解释。
  `tests/CIPIC_subject_003_hrir_final_itdInDelayField.sofa` 里 `Data.Delay` 的值是
  `9, 6, 9, 7, ...`（44100 Hz 下的样点），被当成**秒**后换算成 396900 / 264600 样点，
  量级错了 44100 倍。`mysofa_check` 对此返回 0。

---

## 3. 听者朝向如何影响可接受性

### 3.1 现状

* `ListenerView` **可以缺失**：实测无 `ListenerView` 的文件 `mysofa_check` 返回 0。
  此时库隐含假设"听者朝 +X、头朝 +Z"。
* 若 `ListenerView` 存在且为 `(1,0,0)`（cartesian）或 `(0,0,1)`（spherical），接受。
* 若 `ListenerView` 是**任一其它方向**——即使这在 SOFA 中完全合法（例如听者转头 30°）——
  `mysofa_check` 返回 `MYSOFA_INVALID_FORMAT (10000)`。实测 `(0,1,0)` 与
  `(0,0.5,0.866)` 都被拒。
* `ListenerUp` 与 `ListenerPosition` 的检查是死代码（`check.c:93-112`），
  因此 `ListenerUp=(0,1,0)`（头顶朝 +Y 的合法但旋转过的帧）与
  `ListenerPosition=(2,0,0)`（听者不在原点）都返回 0。

### 3.2 这意味着什么

听者朝向在本实现中被**当成常量而不是数据**：库只接受"未旋转的听者帧"，
并且**在拒绝与忽略之间摇摆**——

* 旋转的 `ListenerView` → 拒绝（把合法的格式限制掉了，这是过窄的限制）；
* 旋转的 `ListenerUp`、非零的 `ListenerPosition` → 接受但**完全忽略**
  （这是过宽，且静默丢失信息）。

无论落到哪一支，`SourcePosition` 都不会被搬进听者帧。因此一个在全局帧里
朝向 +X 测量、但把 `ListenerView` 写成 +X 的文件，与一个把 `ListenerView`
当作"测量时头朝向"而实际数据在另一帧导出的文件，libmysofa 无法区分。
**消费者拿到的方向关系建立在"所有坐标已经共用听者帧且该帧与 +X/+Z 对齐"这一未经验证的假设上。**

---

## 4. 接收器布局如何影响可接受性

### 4.1 两种合法布局与可复算的下标关系

SOFA 的 `ReceiverPosition` 允许两种维度串（`check.c:139-157` 也只认这两种）：

| `DIMENSION_LIST` | 语义 | 扁平下标（C 序，**最后一维变化最快**） |
|---|---|---|
| `R,C,I` | 每个接收器一个位置，与测量无关 | `k(r,c) = 3r + c` |
| `R,C,M` | 每个测量各自给出接收器位置 | `k(r,c,m) = (3r + c)·M + m` |

`Data.IR` 按 `M,R,N` 存储时：`k(m,r,n) = (m·R + r)·N + n`。

`R,C,M` 是为"测量之间听者被重新摆放/换位"准备的布局：每个测量可以有自己的耳位。
注意 `R,C,M` 并不保证耳位真的变化——`tests/TU-Berlin_QU_KEMAR_anechoic_radius_0.5_1_2_3_m.sofa`
（`M=1440`）就用了 `R,C,M`，但逐测量耳位恒为 `(0,−0.09,0)` / `(0,+0.09,0)`，
而同一个文件里变化的是**源**的半径（`SourcePosition.r ∈ [0.5, 3.0]`）。
因此**不能**从"源半径在变"推断"耳位在变"，也不能从"用了 `R,C,M`"推断"耳位真的随测量变化"。
这一点对 §4.2 的检查盲区很关键：`R,C,M` 里的耳位既可能恒定（可直接展平成 `R,C,I`），
也可能真的逐测量不同（本库无法表达）。

### 4.2 检查是按 `R,C,I` 写死的

`check.c:162-172` 直接用 `ReceiverPosition.values[0..5]` 当"接收器 0 的 x,y,z 和接收器 1 的 x,y,z"。代入上面的下标表：

* `R,C,I`：`values[0..5]` 正好是 `(x0,y0,z0,x1,y1,z1)`，语义正确。
* `R,C,M`：`values[0..5]` 是**接收器 0 的 x 分量在 m=0..5 的取值**，即
  `(x0@m0, …, x0@m5)`。于是
  * `M ≥ 6` 时这六个下标全部落在 x 分量块内（`(0·3+0)·M+m`，m=0..5），
    检查退化成"同一份 x0 看六遍"：`|x0|` 仍被查，**y 与 z 一次都不被检查**；
  * `M < 6` 时下标 3..5 跨进了 y 分量块（如 `M=3` 时 `values[3..5]` 是 y0@m0..2），
    于是真实的 y 值被当作"x 或 z"去判，合法的 `y=±0.09` 反而被拒。

实测（构造同几何、只改 M；同一份耳位 `y=±0.09 m` 或荒谬的 `y=±9 m` 结果完全相同）：

```
R,C,M  layout, receivers y = ±0.09 m（真实）或 y = ±9 m（物理荒谬）
  M=2..5  -> check = 10013 (MYSOFA_INVALID_RECEIVER_POSITIONS)   # 下标串入 y 块
  M>=6    -> check = 0                                           # 两种 y 都通过
```

即 `R,C,M` 的接受性**由 M 的大小决定，而不是由接收器几何决定**；`M ≥ 6` 时
耳距、耳高、耳位对称性这些物理约束全部失效。

补充实测（`M=8`）：把接收器的 **x** 造成 ±3 cm 会返回 10013（因为 x 被读到了），
而把 **y1** 写成 +9 m、或把双耳写在同一个 y 上，都返回 0。
逐测量耳位漂移的判定则**是**布局正确的（`check.c:147-154` 用 `offset = (r·C+c)·M`
比较同一 (r,c) 在 M 上的值），容差为 `fequals` 的 1e-5 m；漂移 1e-5 m 通过、
1.1e-5 m 返回 10011。也就是说：布局一旦偏离 `R,C,I`，**恒定性被正确检查，
物理合理性却被跳过**。

### 4.3 合法的 `R,C,M` 若声明为 spherical，会被转换写坏

`mysofa_tocartesian` 只经 `spherical.c:32` 调到 `tools.c:95-102`，以**步长 3** 遍历扁平数组，
完全不看 `DIMENSION_LIST`。对 `R,C,M` 的 `(r,c,m)` 打包，步长 3 会跨到 m 维上。实测把
`tests/TU-Berlin_QU_KEMAR_anechoic_radius_0.5_1_2_3_m.sofa` 的真实数据做一次
`mysofa_tospherical` 后，按物理关系 `k=(3r+c)M+m` 反解得到

```
before : r0 = (0, -0.090, 0) , r1 = (0, +0.090, 0)      ← 正确
after  : r0 = (0,  225.0, 0) , r1 = (0,   45.0, 0)      ← 已损坏
```

数值不再是任何可解释的耳位。同时 `Units` 被改写成 `"degree, degree, meter"`，
`Type` 被改写成 `spherical`，文件表面看起来很"正常"。

### 4.4 头部几何与"哪只耳朵是通道 0"

| 检查 | 阈值 | 物理含义 |
|---|---|---|
| `\|x\| < 0.02` | 2 cm | 双耳近似在同一冠状面（y-z 平面） |
| `\|z\| < 0.02` | 2 cm | 双耳近似等高 |
| `\|y0 + y1\| < 0.02` | 2 cm | 双耳关于 `y=0` 近似对称 |
| `y0 ≥ 0` | — | 第一个接收器在 +Y（听者左侧）|

前三项是"像一颗人头"的合理性判据，合理（但在 `R,C,M` 下只实际检查到 x，见 §4.2）。
第四项才是双耳语义的关键：
SOFA 把 `Data.IR` 的 R 维与 `ReceiverPosition` 的 R 维**按序号对应**，第一个接收器即
第一个滤波器通道。libmysofa 的消费端把通道 0 当**左耳**（`mysofa_getfilter_short`
依次写 `IRleft`、`IRright`，`easy.c:176-181`），因此 `y0 ≥ 0` 的检查实质是
"通道 0 必须是左耳"的声明。注意 `check.c` 里没有 `x0 ≥ 0` 或 `y0 > 0`（严格）的要求，
所以**双耳写在 `y=0` 的同一位置**（`TestSOFA48_netcdf472`、`example_dummy_sofa48`）
也满足"通道 0 是左耳"的形式条件——这一声明在没有耳距时是无内容的。
SOFA 把 `Data.IR` 的 R 维与 `ReceiverPosition` 的 R 维**按序号对应**，第一个接收器即
第一个滤波器通道。libmysofa 的消费端把通道 0 当**左耳**（`mysofa_getfilter_short`
依次写 `IRleft`、`IRright`，`easy.c:176-181`），因此 `y0 ≥ 0` 的检查实质是
"通道 0 必须是左耳"的声明。

但 `check.c:173-202` 对历史上把左右写反的 ARI API（≤1.1.0）**只打印警告然后放行**
（`mylog` 之后照常走到 `return MYSOFA_OK`），于是**两种互为镜像的声明都被接受**。
仓库里就有现成的反例：

```
tests/MIT_KEMAR_normal_pinna.sofa      ReceiverPosition = (0,+0.09,0) (0,-0.09,0)  APIVersion 1.1.1
tests/MIT_KEMAR_normal_pinna.old.sofa  ReceiverPosition = (0,-0.09,0) (0,+0.09,0)  APIVersion 0.4.0
```

前者的 `y0>0` 本来就合法；后者的 `y0<0` 命中 ARI ≤1.1.0 的兼容分支。
两份文件的 `Data.IR`、`SourcePosition` **逐比特相同**（已核对：`max|diff| = 0.0`），
唯一差别是接收器 y 的符号；两份都通过 `mysofa_check` 与 `mysofa_open`。
也就是说：**同一组双耳数据，在库里对应着两套互相矛盾的"哪只耳朵在左"的声明，
而库无法指出哪一套才对。**

---

## 5. 责任划分：表示转换 / 坐标系变换 / 格式限制

| 编号 | 转换 | 归属 | 当前状态 | 依据 |
|---|---|---|---|---|
| C1 | cartesian ↔ spherical（同帧） | 表示转换 | **已实现** `tools.c:61-102` | §2.2 |
| C2 | 全局帧 → 听者帧：平移 `ListenerPosition` | 坐标系变换 | **未实现** | `listener.c` 无；`check.c:108-111` 死代码 |
| C3 | 全局帧 → 听者帧：按 `ListenerView`/`ListenerUp` 旋转 | 坐标系变换 | **未实现** | 同上；`check.c:94-105` 死代码 |
| C4 | 逆向：听者帧 → 全局帧 | 坐标系变换 | **未实现** | — |
| C5 | 单位缩放（cm/mm→m，rad→deg） | 坐标系变换（量纲） | **未实现**，只改字符串 | `spherical.c:12,30` |
| C6 | 轴序/手性重定义（如 −Y 为左、方位顺时针） | 坐标系变换 | **未实现** | `tools.c:61-85` 写死 |
| C7 | 双耳通道重排（ch0↔ch1） | 坐标系变换（离散旋转） | **未实现** | `easy.c:176-181` 写死顺序 |
| C8 | `R,C,M` → `R,C,I` 展平 / 反之 | 表示转换（布局） | **未实现**，且转换按 `R,C,I` 步长处理会写坏 | `tools.c:87-102` |
| C9 | 方向型数组（`ListenerView`/`ListenerUp`）与位置型数组区别对待 | 表示转换 | **未实现** | `spherical.c:17-24,35-42` 一视同仁 |
| C10 | `Type` 缺失时的推断（按数值范围猜 spherical/cartesian） | 表示转换 | **未实现**；只按属性字符串触发 | `spherical.c:9,27` |
| C11 | 非 SOFA 角约定（如 θ 从 +Z 起算、φ 从 +Y 起算） | 坐标系变换 | **未实现** | `tools.c:68-69` |
| C12 | 圆柱坐标等第三种 `Type` | 坐标系变换 | **未实现**，且被静默放行 | 见 §6.1 |
| C13 | 依据 IR 能量/ITD 校验通道与耳位一致性 | 校验 | **未实现** | `mysofa_check` 全程不看 `Data.IR` |
| C14 | `Data.Delay` 单位/维度校验 | 格式限制 | **未实现**（只查 `DIMENSION_LIST`，不查 `elements`，不查 `Units`） | `check.c:127-131` |

**关键区分**：C1 的"已实现"常被误读为"C2/C3 也实现了"。二者公式不同、输入不同
（C1 只用一个三元组自身；C2/C3 还需要 `ListenerPosition` 等另外的数组），且
C1 的结果在数值上**恰好等于** C2/C3 的恒等特例。所以当文件恰好是"未旋转、原点在听者"
时，看不出差别；一旦不是，错误不会报出，只会静默产生一个错误的方位。

---

## 6. 逐属性的可接受性映射

### 6.1 `SourcePosition`

| 情形 | `mysofa_check` | `mysofa_open*` | 物理后果 |
|---|---|---|---|
| `Type=spherical, Units=degree, degree, meter` | 0 | 正常 | 正确（`tocartesian` 生效） |
| `Type=cartesian, Units=meter` | 0 | 正常 | 正确（`tocartesian` 为 no-op） |
| `Type` 缺失 | 0 | **失败**（`lookup_init` NULL → `MYSOFA_INTERNAL_ERROR`） | 错误信息与真实原因（缺 Type）无关 |
| `Type=cylindrical` | 0 | **失败**（同上） | 与上同一症状，无法区分 |
| `Units=radian, …` | 0 | 正常 | **静默错位**（按度解释） |
| `Units=degree, degree, centimeter` | 0 | 正常 | **静默错位**（按米解释） |
| `elements ≠ C·M` | **0** | **失败**（`easy.c:61-65`） | 校验分散在两处 |

注意 `mysofa_check` 自己不做 `elements == C·M`，这个约束只在 `open` 管线里出现。
用 `mysofa_load` + 手工调用各函数的使用者会绕过它。

### 6.2 `ReceiverPosition`

| 情形 | 结果 | 说明 |
|---|---|---|
| `R,C,I`, `Type=cartesian`, y 对称、\|x\|,\|z\|<2 cm | 0 | 唯一被"完整"检查的分支 |
| `R,C,I`, `y0<0` 且生产者为 ARI ≤1.1.0 | 0（仅警告） | 历史兼容；通道顺序实际未纠正 |
| `R,C,I`, `y0<0` 且其它生产者 | 10013 | 拒绝 |
| `R,C,I`, 双耳重合 `(0,0,0),(0,0,0)` | **0** | 无几何信息，但接受 |
| `R,C,I`, y=±9 m（远离头部） | **0** | 耳距根本不被检查（±0.02 m 与 ±0.5 m 同样通过） |
| `R,C,I`, 耳距 4 cm 或 1 m | **0** | 只查 `\|y0+y1\|`，不查 `\|y0−y1\|` |
| `R,C,I`, y0=y1=+0.09 m（双耳同侧） | 10013 | 由 `\|y0+y1\|=0.18` 拒绝，不是"查耳距" |
| `R,C,I`, 双耳 z=+0.5 m | 10013 | `values[2]=z0` 超出 2 cm |
| `R,C,I`, 双耳 x=+1 cm / +2.1 cm | 0 / 10013 | 阈值就是 2 cm |
| `R,C,M`, M≥6 | **0**，但只检查 x（见 §4.2） | y/z 任意、耳距任意都通过 |
| `R,C,M`, M<6 | 10013 | 合法资料被拒（下标串入 y 块） |
| `R,C,M`, x=±3 cm | 10013 | x 恰好在被读到的下标上，因此被拒 |
| `R,C,M`, y 双耳重合 / y1=+9 m | **0** | y 从未被检查 |
| `R,C,M`, 逐测量耳位漂移 >1e-5 m | 10011 | 恒定性检查是按正确布局做的（`check.c:147-154`） |
| `Type=spherical` | 10012 | 拒绝；但手工先 `tocartesian` 再 `check` 就通过（顺序依赖） |

**顺序依赖**：`easy.c` 是"先 check 再 tocartesian"，所以 spherical 的接收器永远进不来；
而 `tests/check.c:23` 是"先 check 再 tocartesian"也一样。反过来先转换就能过。
同一份数据，通过与否取决于调用顺序——这说明 `check` 的职责边界（结构 vs 语义）没有定义清楚。

### 6.3 `Data.Delay` 与 `Data.IR`

* `Data.Delay` **可完全缺失**：`mysofa_check` 返回 0，`easy.c` 也不检查；随后
  `mysofa_interpolate` 在 `interpolate.c:28-34` 直接解引用 `DataDelay.values`，
  实测**段错误**。这是"接受但不可用"的典型：接受性判据没有覆盖后续必需的前置条件。
* `Data.Delay` 的 `elements` 不被校验：声明 `M,R` 却只给 2 个元素时 `check` 返回 0。
* `Data.IR` 的维度完全不被 `mysofa_check` 校验，只在 `resample.c:27` 间接要求
  `elements == R·M·N`。

---

## 7. 资料被接受且保留双耳空间含义的必要条件

下面把"能被接受"与"接受后双耳含义仍然成立"分开列。**只有 §7.2 全部满足，
`mysofa_getfilter_*` 给出的左右耳与被请求的方位才有物理意义。**

### 7.1 结构可接受性（libmysofa 自己强制）

1. `Conventions=SOFA`，`SOFAConventions=SimpleFreeFieldHRIR`，`DataType=FIR`
   （`check.c:54-58`）。⇒ 排除 `SimpleFreeFieldHRTF`、`GeneralFIR-E`、
   `MultiSpeakerBRIR`（仓库中 `tests/testfile.sofa`、`tests/D1_48K_24bit_0.3s_FIR_SOFA.sofa`
   均被拒，rc=20）。这一条在 `mysofa_load` 阶段就生效（`reader.c:292` 只查
   `Conventions=SOFA`），`SOFAConventions`/`DataType` 在 `mysofa_check` 才查。
2. `I=1, C=3, E=1, R=2, M>0`（`check.c:66`）。⇒ 只支持双耳、单发射器、单 IR 样本率。
3. 所有数值变量为 double（`reader.c:188`）。⇒ 单精度 SOFA 被拒。
4. `SourcePosition: M,C`，`ReceiverPosition: R,C,I|R,C,M`，
   `Data.SamplingRate: I`，`Data.Delay: I,R|M,R`（若存在）。
5. `EmitterPosition` 存在且位于原点；`ListenerView`（若存在）必须与 +X 对齐，
   且 `Type` 与数值必须按 `check.c:82-89` 的组合配对。

### 7.2 双耳含义保持（libmysofa **不**强制，必须由数据保证）

6. **同帧前提**：`SourcePosition` 与 `ReceiverPosition` 已经表达在同一听者帧中，
   即 `ListenerPosition = 0` 且 `ListenerView = +X`、`ListenerUp = +Z`。
   若文件用非恒等的 `ListenerPosition/View/Up` 表达了旋转或平移，必须先由生产方或
   消费方完成 C2/C3，否则 `mysofa_lookup` 的"最近方向"是在错误的帧里找的。
7. **单位是 SI**：长度用 metre/meter，角度用 degree，`Data.Delay` 用秒。
   非 SI 必须先缩放（C5），因为库只改字符串不缩放。
8. **`Type` 与数值编码一致**：声明 `spherical` 的必须是 (φ,θ,r)，声明 `cartesian`
   的必须是 (x,y,z)。因为转换只由属性字符串触发（C10），不一致时转换要么不发生
   （`lookup_init` 失败）要么把错误的数当成正确格式解释。
9. **`ReceiverPosition` 必须是 `R,C,I`，或 `R,C,M` 但逐测量耳位恒定**：
   否则 `check` 的几何判据失效（M≥6 只查 x / M<6 误拒），且 `R,C,M` 若再被
   `tocartesian/tospherical` 处理会被写坏（C8）。
10. **`R,C,M` 资料在进入本库前应展平为 `R,C,I`**（若各测量耳位一致），
    否则 `Data.IR` 与耳位的配对关系无法被本库正确重建。
11. **通道 0 = 左耳**（+Y 侧），且 `ReceiverPosition[0].y ≥ 0`。
    历史上 ARI ≤1.1.0 的镜像写法虽然被接受，但其 `Data.IR` 通道顺序与声明的
    耳位相反；消费方必须按 §4.4 的实测判据（C13）自行判定，库不会替它判定。
12. **头部几何合理**：`|x|,|z| < 2 cm`，`|y0+y1| < 2 cm`，并且 `|y0−y1|` 与真实耳距
    同量级（`tests/` 的 16 份集中在 0.175–0.180 m，`Mesh2HRTF.sofa` 为 0.124 m）。
    最后一项**库完全不查**（实测 4 cm 与 1 m 都通过）；双耳重合（`(0,0,0)`）也被接受，
    但此时任何 ILD/ITD 判据都退化，双耳含义只能靠 `Data.IR` 自身承担。
13. **`Data.Delay` 存在**且语义为秒。否则 `open` 成功、首次插值崩溃。

### 7.3 判据之间的依赖

```
结构可接受 (7.1)  ──必要但不充分──▶  能 open
                                      │
双耳含义保持 (7.2) ──必要──▶  open 后 getfilter 的左右/方位才可信
```

`mysofa_check` 只覆盖 7.1 的主干，**不覆盖 7.2 的任何一条**。因此"文件能加载"
不能作为"格式已归一化"的证据。

---

## 8. 可复算的验证判据

设接收器 `r0, r1`（按 §4.1 的下标关系解码），源 `s`，声速 `c=343 m/s`，采样率 `fs`。

| 判据 | 公式 | 通过条件 | 说明 |
|---|---|---|---|
| V1 布局解码 | `R,C,I: k=3r+c`；`R,C,M: k=(3r+c)M+m` | 同 (r,c) 在 m 上恒定（容差 1e-5 m） | 用错公式会把 0 当成耳位 |
| V2 耳距 | `d = ‖r1−r0‖` | `0.12 m ≤ d ≤ 0.20 m` | `tests/` 的 16 份 0.175–0.180 m；另用同一工具转出的 `tests/Mesh2HRTF.sofa` 为 0.124 m |
| V3 几何 ITD | `τ_geo = (‖s−r0‖ − ‖s−r1‖)/c · fs` | 与 V4 同号 | >0 表示通道 0 到达更晚 |
| V4 实测 ITD | `τ_meas = argmax_n \|h0[n]\| − argmax_n \|h1[n]\|` | 与 V3 同号 | 峰值法对真实头部有 1.0–1.4× 高估，见附带表 |
| V5 ILD 归属 | `E_i = Σ h_i[n]²`（在探针源上） | `argmax E_i` 等于 `argmin ‖s−r_i‖` | 直接检验"哪只耳朵是通道 i" |
| V6 镜像一致性 | `h(φ,ch_i)` 与 `h(−φ,ch_{1−i})` 的归一化互相关 | 显著高于与 `h(−φ,ch_i)` 的相关 | 不满足 ⇒ 左右通道或方位符号之一被写错 |
| V7 上界 | `\|τ_meas\| ≤ (d/2)/c·(π/2+1)·fs` | 峰值法允许 2× 余量 | 远超则说明布局解码或通道对应有误 |
| V8 表示往返 | `c2s(s2c(p)) ≈ p`，`az∈[0,360)`、`θ∈[−90,90]` | 是 | 只验证 C1，不验证 C2/C3 |
| V9 刚体性 | 任意 `i,j`：`‖p_i−p_j‖` 转换前后不变 | 误差 < 1e-5 | 违反 ⇒ 布局步长用错（C8） |

### 8.1 自带资料的复算结果

对 `tests/*.json.bz2`（由本仓库自己的 `mysofa2json -s` 生成）原样运行附录 A 的脚本，
逐字输出如下（`probe` 为探针源的方位/仰角，单位度；`tau_geo` = V3，单位样点，
`>0` 表示通道 0 更远；`dpeak` = V4；`|dpeak|/wood` 为 V7 比值；`near`/`geom` 见表头说明）：

| file | layout | r0 | r1 | d | probe | tau_geo | dpeak | \|dpeak\|/wood | near | geom | mirror | verdict |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| CIPIC_subject_003_hrir_final | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/10.0 | +22.8 | -37 | 1.24 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| FHK_HRIR_L2354 | R,C,I | (+0.0000,-0.0875,+0.0000) | (+0.0000,+0.0875,+0.0000) | 0.175 | 90.0/-0.0 | +24.5 | -37 | 1.18 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| H20_44K_16bit_256tap_FIR_SOFA | R,C,I | (+0.0000,+0.0900,+0.0000) | (+0.0000,-0.0900,+0.0000) | 0.180 | 90.0/0.0 | -23.1 | -40 | 1.34 | ch0 | ch0 | swap | ok |
| LISTEN_1002_IRC_1002_C_HRIR | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/0.0 | +25.2 | -34 | 1.05 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| MIT_KEMAR_large_pinna | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/0.0 | +23.1 | -40 | 1.34 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| MIT_KEMAR_normal_pinna | R,C,I | (+0.0000,+0.0900,+0.0000) | (+0.0000,-0.0900,+0.0000) | 0.180 | 90.0/0.0 | -23.1 | -31 | 1.04 | ch0 | ch0 | swap | ok |
| MIT_KEMAR_normal_pinna.old | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/0.0 | +23.1 | -31 | 1.04 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| Pulse | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/10.0 | +24.8 | +0 | 0.00 | - | ch1 | ambig | ok |
| TU-Berlin_QU_KEMAR_anechoic_radius_0.5_1_2_3_m | R,C,M | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/0.0 | +23.1 | -31 | 1.04 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| TU-Berlin_QU_KEMAR_anechoic_radius_0.5m | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/0.0 | +23.1 | -31 | 1.04 | ch0 | ch1 | swap | ear/receiver contradiction; ITD sign contradiction |
| TestSOFA48_netcdf472 | R,C,I | (+0.0000,+0.0000,+0.0000) | (+0.0000,+0.0000,+0.0000) | 0.000 | 90.0/0.0 | +0.0 | -33 | 0.00 | ch0 | ch1 | same | no receiver geometry |
| dtf_nh2 | R,C,I | (+0.0000,+0.0900,+0.0000) | (+0.0000,-0.0900,+0.0000) | 0.180 | 90.0/0.0 | -25.2 | -28 | 0.86 | ch0 | ch0 | swap | ok |
| example_dummy_sofa48 | R,C,I | (+0.0000,+0.0000,+0.0000) | (+0.0000,+0.0000,+0.0000) | 0.000 | 90.0/0.0 | +0.0 | +0 | 0.00 | - | ch1 | ambig | no receiver geometry |
| example_dummy_sofa48_with_user_defined_variable | R,C,I | (+0.0000,+0.0000,+0.0000) | (+0.0000,+0.0000,+0.0000) | 0.000 | 90.0/0.0 | +0.0 | +0 | 0.00 | - | ch1 | ambig | no receiver geometry |
| hrtf_c_nh898 | R,C,I | (+0.0000,+0.0900,+0.0000) | (+0.0000,-0.0900,+0.0000) | 0.180 | 90.0/0.0 | -25.2 | -32 | 0.99 | ch0 | ch0 | swap | ok |
| tester | R,C,I | (+0.0000,-0.0900,+0.0000) | (+0.0000,+0.0900,+0.0000) | 0.180 | 90.0/10.0 | +24.8 | +40 | 1.24 | ch0 | ch1 | same | ear/receiver contradiction |

11 of the analysed files show at least one finding.

合计 16 份双耳资料：8 份报出“耳位/通道矛盾”或“ITD 符号与几何相反”，
3 份没有任何耳位几何（双耳重合于原点），其余 5 份通过脚本判定为 ok
（其中 `Pulse` 是合成脉冲，左右通道相同，本身不携带耳别信息；`dtf_nh2` /
`hrtf_c_nh898` / `MIT_KEMAR_normal_pinna` / `H20` 的通道能量确实与声明耳位一致）。
它们**全部**通过 `mysofa_check` 与 `mysofa_open`（`mysofa2json -c` 返回 0）。
这正是 §4.4 所述“两套互为镜像的声明都被接受”的统计表现：ARI 0.4 时代写成
`y0 < 0` 的资料，其 `Data.IR` 通道 0 实际是左耳，但声明说它在 −Y。

**`|dpeak|/wood` 一列不是拒绝判据**：峰值法在真实头部+耳廓上系统性高估。
这 16 份里有耳距几何的是 13 份，其中 `Pulse` 是左右相同的合成脉冲（比值 0），
剩下 12 份落在 0.86–1.34，所以脚本只在超过 2× 时才报告。
真正的判据是 V3/V4 的符号一致与 V5 的耳别归属。
V5 只在**探针那一个源**上判定（`near` 列），这样 `no receiver geometry` 的资料不会被
能量阈值悄悄排除，读表时 `near`/`geom` 两列与 `verdict` 一一对应。

### 8.2 标定过的确定性反例（构造，不依赖真实测量）

* 同几何 `R,C,I`，把 `y0` 从 `+0.09` 改成 `−0.09`：`check` 从 0 变 10013（非 ARI 生产者）；
  若同时写 `APIName="ARI SOFA API for Matlab/Octave"` 与 `APIVersion="1.1.0"`（满足 ≤1.1.0），
  则又变回 0；`APIVersion="1.1.1"` 仍为 10013。
* 同几何 `R,C,M`：`M=2..5` 全部 10013，`M≥6` 全部 0；把 `y` 改成 ±9 m、或把双耳写在
  同一 y 上，`M≥6` 仍为 0；把 `x` 改成 ±3 cm 则 10013。
* `ListenerView` 接受矩阵：`cartesian (1,0,0)` → 0；`spherical (0,0,1)` → 0；
  `spherical (1,0,0)` → 10000；`cartesian (0,0,1)` → 10000。
  即 `Type` 与数值的匹配是硬编码的，不是"方向是否为 +X"的几何判断。
* 双耳重合 `(0,0,0)`：`check=0`。
* `ListenerPosition=(2,0,0)`、`ListenerUp=(0,1,0)`：`check=0`（被忽略）；`ListenerView=(0,1,0)`：10000。
* `Type=cylindrical`：`check=0`，`lookup_init` 返回 NULL，`open` 报 `MYSOFA_INTERNAL_ERROR`。
* 无 `Data.Delay`：`check=0`，`mysofa_interpolate` 段错误。
* `R,C,M` 声明为 spherical 后 `tospherical`：物理耳位从 `(0,±0.09,0)` 变成 `(0,225/45,0)`。

---

## 9. 结论：现有坐标转换是否足以完成格式归一化

**不足。** 具体到"不同测量工具导出的 SOFA 统一到听者坐标系"：

1. **能做**：把同一帧内的 spherical 源转换为 cartesian（C1），并因此让
   `mysofa_lookup` / `mysofa_interpolate` 可以工作；`c2s` 会把方位角规范化到
   `[0,360)`、仰角折叠到 `[−90,90]`。
2. **不能做**：把全局帧的源搬到听者帧（C2/C3/C4）；把厘米/毫米/弧度换算到 SI（C5）；
   把非 +X/+Z 的听者朝向补偿进来（C3）；重排双耳通道（C7）；把 `R,C,M` 展平（C8）；
   区分方向向量与位置（C9）；处理 `Type` 缺失或第三种类型（C10/C12）；
   用 `Data.IR` 反证通道/耳位一致性（C13）。
3. **会让事情更糟的路径**：对 `R,C,M` 调用 `tocartesian`/`tospherical`（C8），
   会把耳位写坏且不报错；对 `Units` 非 SI 的文件，库会把厘米数当米、把弧度当度，
   并把 `Units` 字符串改写为 SI，使下游无法察觉（C5）。

因此，**要把多来源资料归一化到听者坐标系，必须在本库之外（或新增 API）完成
C2–C8 与 C13**；本库的 `tocartesian` 只能作为归一化流程中"最后一步同帧表示统一"。

若只能在现有 API 内使用，接受一份资料并保留双耳空间含义的**最小必要条件**是：

> `SimpleFreeFieldHRIR` + `DataType=FIR` + 所有变量 double + `SourcePosition: M,C` 且
> `Type` 与数值一致 + `ReceiverPosition: R,C,I`（或耳位恒定的 `R,C,M`）+
> `Type=cartesian` + `|x|,|z|<2cm`、`|y0+y1|<2cm`、`d≈0.18m` + `y0≥0` 且
> **通道 0 实际为左耳**（须用 V3–V6 自行验证，库不验证）+ 全部长度用米、角度用度、
> `Data.Delay` 存在且单位为秒 + `ListenerPosition=0`、`ListenerView=+X`、`ListenerUp=+Z`。

其中 §7.2 的第 6–13 条，`mysofa_check` 都**不**检查。

**职责边界总结**（对应 §5 的 C 编号）：

| 若要归一化…… | 责任归属 | 本库现状 |
|---|---|---|
| 把 `Type=spherical` 的源改写成 cartesian | 表示转换（C1） | 已实现 |
| 把全局帧坐标搬到听者帧（平移+旋转） | 坐标系变换（C2/C3） | **无**，且 `Listener*` 被忽略/被拒 |
| 把 cm / mm / rad 换成 SI | 坐标系变换（C5） | **无**，且会把 `Units` 改写成 SI，掩盖问题 |
| 统一轴序、手性、方位零点和旋向 | 坐标系变换（C6/C11） | **无**，公式写死在 `tools.c` |
| 让通道 0 稳定为左耳 | 坐标系变换（C7） | **无**，且镜像声明都可能被接受（§4.4） |
| 把 `R,C,M` 展平为 `R,C,I` | 表示转换（C8） | **无**，按 `R,C,I` 步长转换会写坏 |
| 拒绝单位/布局/通道不自洽的资料 | 格式限制（C13/C14） | **无**，`check` 不看 `Data.IR`、不看 `Units`、不看 `Data.Delay.elements` |

---

## 附录 A：复算脚本

把下列脚本保存为 `verify_layout.py`，在仓库根目录运行
`python3 -I verify_layout.py tests`。它只读 `tests/*.json.bz2`（由本仓库的
`mysofa2json -s` 生成，生成命令为
`./build-fb2-baseline/src/mysofa2json -s tests/NAME.sofa | bzip2 > tests/NAME.json.bz2`），
只依赖 Python 3 标准库。

```python
#!/usr/bin/env python3
"""Recompute the listener-frame invariants that libmysofa 1.3.5 relies on."""
import bz2, glob, json, math, os, sys

C = 343.0          # speed of sound [m/s]
PROBE_AZ = 90.0    # SOFA azimuth of the listener's LEFT (+Y)


def load(path):
    with bz2.open(path, "rb") as f:
        return json.loads(f.read().decode("latin-1"))


def sph2cart(az, el, r):
    t, p = math.radians(el), math.radians(az)
    return (r*math.cos(t)*math.cos(p), r*math.cos(t)*math.sin(p), r*math.sin(t))


def receivers(V, D):
    """Return (r0, r1, layout, per_measurement_constant).

    netCDF is C order, so the LAST listed dimension varies fastest.
    For 'R,C,M' the flat index of component c, receiver r, measurement m is
        k = (r*C + c)*M + m          # NOT 3*(r*M+m) + c
    """
    v = V["ReceiverPosition"]["Values"]
    dims = V["ReceiverPosition"]["DimensionNames"]
    M = D["M"]
    if dims == ["R", "C", "I"]:                       # k = 3*r + c
        return tuple(v[0:3]), tuple(v[3:6]), "R,C,I", True
    if dims == ["R", "C", "M"]:                       # k = (3*r + c)*M + m
        t = lambda r, m: tuple(v[(r*3 + c)*M + m] for c in range(3))
        const = all(abs(t(r, m)[c] - t(r, 0)[c]) < 1e-5
                    for r in (0, 1) for m in range(M) for c in range(3))
        return t(0, 0), t(1, 0), "R,C,M", const
    raise ValueError(dims)


def ncc(a, b):
    s = sum(x*y for x, y in zip(a, b))
    ea, eb = sum(x*x for x in a), sum(x*x for x in b)
    return s/math.sqrt(ea*eb) if ea > 0 and eb > 0 else 0.0


def mirror_score(seg, pairs):
    sw = sum(0.5*(ncc(seg(m, 0), seg(j, 1)) + ncc(seg(m, 1), seg(j, 0)))
             for m, j in pairs)/len(pairs)
    sm = sum(0.5*(ncc(seg(m, 0), seg(j, 0)) + ncc(seg(m, 1), seg(j, 1)))
             for m, j in pairs)/len(pairs)
    return ("swap" if sw > sm + 0.02 else
            "same" if sm > sw + 0.02 else "ambig")


def analyse(path):
    doc = load(path)
    V, D = doc.get("Variables", {}), doc.get("Dimensions", {})
    if not all(k in V for k in ("SourcePosition", "ReceiverPosition", "Data.IR")):
        return None
    if D.get("R") != 2:
        return None
    try:
        r0, r1, layout, const = receivers(V, D)
    except (ValueError, KeyError):
        return None
    M, R, N = D["M"], D["R"], D["N"]
    fs = V["Data.SamplingRate"]["Values"][0]
    sp, ir = V["SourcePosition"]["Values"], V["Data.IR"]["Values"]
    seg = lambda m, r: ir[(m*R + r)*N:(m*R + r + 1)*N]
    d = math.dist(r0, r1)

    # probe: lateral source nearest +90 deg, lowest |elevation|  (V3/V4)
    m = min(range(M), key=lambda k: (
        min(abs(sp[3*k] % 360 - PROBE_AZ), 360 - abs(sp[3*k] % 360 - PROBE_AZ)),
        abs(sp[3*k+1])))
    az, el, rad = sp[3*m] % 360, sp[3*m+1], sp[3*m+2]
    s = sph2cart(az, el, rad)
    tau_geo = (math.dist(s, r0) - math.dist(s, r1))/C*fs        # >0 => ch0 late
    c0, c1 = seg(m, 0), seg(m, 1)
    p0 = max(range(N), key=lambda i: abs(c0[i]))
    p1 = max(range(N), key=lambda i: abs(c1[i]))
    tau_peak = p0 - p1                                          # V4
    e0, e1 = sum(x*x for x in c0), sum(x*x for x in c1)
    ch0_near = None if e0 == e1 else (0 if e0 > e1 else 1)       # V5
    geom_near = 0 if math.dist(s, r0) < math.dist(s, r1) else 1
    wood = (d/2)/C*(math.pi/2 + 1)*fs                            # V7 bound

    # V6 mirror pairing (O(M^2) is fine for the shipped grids)
    ang = [(sp[3*k] % 360, sp[3*k+1], sp[3*k+2]) for k in range(M)]
    pairs, used = [], set()
    for k in range(M):
        a, e, r = ang[k]
        tgt, best = (-a) % 360, None
        for j in range(M):
            if j == k:
                continue
            a2, e2, r2 = ang[j]
            if abs(e2 - e) > 1 or abs(r2 - r) > 1e-3:
                continue
            df = min(abs((a2 - tgt) % 360), 360 - abs((a2 - tgt) % 360))
            if best is None or df < best[0]:
                best = (df, j)
        if best and best[0] <= 2:
            key = tuple(sorted((k, best[1])))
            if key not in used:
                used.add(key)
                pairs.append((k, best[1]))
    mir = mirror_score(seg, pairs) if len(pairs) >= 20 else "n/a"

    return dict(name=os.path.basename(path).replace(".json.bz2", ""),
                layout=layout, const=const, r0=r0, r1=r1, d=d, az=az, el=el,
                tau_geo=tau_geo, tau_peak=tau_peak, wood=wood,
                ch0_near=ch0_near, geom_near=geom_near, mir=mir)


def main(root):
    print("| file | layout | r0 | r1 | d | probe | tau_geo | dpeak | |dpeak|/wood "
          "| near | geom | mirror | verdict |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
    bad = 0
    for p in sorted(glob.glob(os.path.join(root, "*.json.bz2"))):
        r = analyse(p)
        if r is None:
            continue
        notes = []
        if r["d"] == 0:
            notes.append("no receiver geometry")
        else:
            if r["ch0_near"] is not None and r["ch0_near"] != r["geom_near"]:
                notes.append("ear/receiver contradiction")     # V5
            if r["tau_peak"] != 0 and (r["tau_geo"] > 0) != (r["tau_peak"] > 0):
                notes.append("ITD sign contradiction")         # V3 vs V4
            if r["tau_peak"] and abs(r["tau_peak"]) > 2*r["wood"]:
                notes.append("|ITD| > 2x Woodworth")           # V7 (loose)
        if not r["const"]:
            notes.append("receivers vary with M")              # V1
        if notes:
            bad += 1
        print("| %s | %s | (%+.4f,%+.4f,%+.4f) | (%+.4f,%+.4f,%+.4f) | %.3f "
              "| %.1f/%.1f | %+.1f | %+d | %.2f | %s | %s | %s | %s |" % (
                  r["name"], r["layout"], *r["r0"], *r["r1"], r["d"],
                  r["az"], r["el"], r["tau_geo"], r["tau_peak"],
                  abs(r["tau_peak"])/r["wood"] if r["wood"] else 0.0,
                  "ch%d" % r["ch0_near"] if r["ch0_near"] is not None else "-",
                  "ch%d" % r["geom_near"], r["mir"],
                  "; ".join(notes) or "ok"))
    print("\n%d of the analysed files show at least one finding." % bad)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "tests"))
```

### 附录 B：最小复现（C 侧）要点

下列行为全部在 `build-fb2-baseline/src/libmysofa.so.1.3.5` 上实测（合成 `MYSOFA_HRTF`
喂给 `mysofa_check`，或加载 `tests/` 中的文件）：

| 复现 | 结果 |
|---|---|
| 两份逐比特相同的 IR，仅接收器 y 取反 | 二者 `check` 均为 0（`tests/MIT_KEMAR_normal_pinna{,.old}.sofa`） |
| `R,C,M` 且 `M=6..1440`，耳位 `y=±9 m`、双耳同 y | `check=0` |
| `R,C,M` 且 `M=2..5`（合法 `y=±0.09`） | `check=10013` |
| `R,C,M` 且 x=±3 cm | `check=10013`（x 被读到） |
| `R,C,M` 逐测量漂移 1e-5 m / 1.1e-5 m | `check=0` / `10011` |
| `R,C,M`（真实 TU-Berlin 数据）做 `tospherical` | 物理耳位 `(0,±0.09,0)` → `(0,45/225,0)` |
| `Units=…centimeter` 的源 | `check=0`；`tocartesian` 后 `Units` 改写为 `meter`，数值不变（100 cm → “100 m”） |
| `Units=…centimeter` 的接收器 | `check=0`；`tocartesian` 不改（本来就是 cartesian），`Units` 仍写 `centimeter` |
| `Units=radian`，`az=π/2` | `check=0`；按度解释，坐标偏离约 1.57° |
| `Data.Delay` 缺失 | `check=0`；`mysofa_interpolate` 段错误 |
| `Data.Delay` 为 `M,R` 但只有 2 个元素 | `check=0` |
| `SourcePosition` 只有 3 个值（`M=2`） | `check=0`；`open` 在 `easy.c:61` 才失败 |
| `ListenerView=(0,1,0)` | `check=10000` |
| `ListenerUp=(0,1,0)`、`ListenerPosition=(2,0,0)` | `check=0` |
| `SourcePosition.Type=cylindrical` | `check=0`；`lookup_init` 返回 NULL |
| `ReceiverPosition.Type=spherical` | `check=10012`；先转换再 check 则 0 |

错误码对照：`10000 INVALID_FORMAT`、`10005 INVALID_DIMENSIONS`、
`10007 INVALID_COORDINATE_TYPE`、`10008 ONLY_EMITTER_WITH_ECI_SUPPORTED`、
`10011 RECEIVERS_WITH_RCI_SUPPORTED`、`10012 RECEIVERS_WITH_CARTESIAN_SUPPORTED`、
`10013 INVALID_RECEIVER_POSITIONS`、`10014 ONLY_SOURCES_WITH_MC_SUPPORTED`
（`src/hrtf/mysofa.h:112-130`）。
