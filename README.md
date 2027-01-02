# STM32 四车接力与自动出入库

四辆车共用 STM32F103C8T6 + FreeRTOS 固件。车头朝向主线，出库后右转，沿赛道逆时针行驶。过终点后依次经过 1、2、3、4 号库，车号与目标库线序号一致。车辆原地右转后正向入库，不倒车。

**当前为完整接力流程，车号由 RELAY_CAR_ID 指定。** 起点不计入终点次数。进入绕圈阶段满 4 秒后，**首次有效全黑** 即进入 `BAYS`。确认目标库线后前移、原地右转，再直行入库。两侧最外探头负责纠偏，五路全黑时停车。

## 代码和参数入口

| 文件 | 用途 |
| --- | --- |
| [config.h](modules/Inc/config.h) | `RELAY_CAR_ID`、ADC 阈值、按键时序。编译时的 `-DRELAY_CAR_ID` 优先于头文件默认值 |
| [course_config.h](modules/Inc/course_config.h) | 各阶段速度、转向时间、终点次数、车位顺序及测试模式 |
| [course.c](modules/Src/course.c) / [course.h](modules/Inc/course.h) | `Course_Update()` 状态机、传感器事件、计数和故障处理 |
| [track.c](modules/Src/track.c) | ADC + DMA 采样，生成从左到右的五位黑线掩码 |
| [freertos.c](Core/Src/freertos.c) | 底盘任务、巡线 PID 差速输出、OLED 显示和无线任务 |
| [relay.c](modules/Src/relay.c) | 按键放行、无线接收、交棒和重试 |
| [test_course.c](tests/test_course.c) | 用模拟探头输入和时间检查状态机，不依赖实车 |

## 上电测试

在 `modules/Inc/course_config.h` 设置两个开关，按实际车号重新编译烧录。两项同时开启会编译报错。开启任一测试后，上电或复位都会立即起步，OLED 启动来源显示 `A`。

| COURSE_TEST_TRACK | COURSE_TEST_RELAY | 行为 |
| --- | --- | --- |
| 0 | 0 | 正常按键或无线启动 |
| 1 | 0 | 直接进入 TRACK，使用原有 PID、COURSE_RUN_SPEED 和丢线搜线逻辑。忽略按键、无线、起终点和赛程超时，保留 ADC 故障停车。结束测试请断开电机电源。 |
| 0 | 1 | 本车直接出库、右转、识别起点。完整接力时，1 号继续跑，2～4 号在起点等待前车放行。 |

四车联调若要自动起步，只给 1 号开启 `COURSE_TEST_RELAY`，其余车两项均设为 0。单车只测到起点停车时，开启 `COURSE_TEST_RELAY` 并设置 `COURSE_TEST_STOP = 1`，恢复完整接力时将其改回 0。

## 启动与交棒

- 1 号车长按 PC14 启动，低电平有效。`KEY_DEBOUNCE_MS = 30`，`KEY_HOLD_MS = 500`。
- 1 号车确认起点后直接绕圈，向 2 号车发 `0x01`。2～4 号车收到前车的 `0x01` 后出库右转，确认起点时停车，屏幕显示 `HOLD`。重复的 `0x01` 不会放行。
- 前车确认终点时发 `0x02`，随后正常找库。后车获准从起点出发时才开始计圈，并向再下一辆发 `0x01`。4 号车只接收。出库途中提前收到的放行会保留到起点，确认起点停车一帧后出发。
- 两条命令各最多尝试 20 次，间隔 100 ms。未收到放行时持续停车。四辆车需统一更新固件，每轮前全部复位。`COURSE_ALLOW_LOCAL_START = 1` 时允许 2～4 号车按键出库，完整流程仍需无线放行。单车测试可用 `COURSE_TEST_STOP = 1` 或 `2`。

## 行驶与判线

### 1. 出库与找起点

`WAIT → EXIT → ALIGN → TURN → START`

1. 直行出库。四辆车均要求连续两帧五路全黑（`0x1F`）才确认出库线，任一路变白就重新计帧。起步时已压住的横线也会计入。若 3 秒内未确认横线则停车报 F1。
2. 确认主线后继续直行 `GARAGE_EXIT_ADVANCE_MS = 50 ms`，然后以左轮 +65、右轮 −65 原地右转。出库不按固定角度计时结束。
3. 前移结束当帧先执行原地右转。右内（A1）和右外（A0）同时为白持续 `GARAGE_TURN_CLEAR_MS = 4 ms` 后，才接受新的右侧黑线。重新压到横线会重置离线确认。右转满 `GARAGE_TURN_MIN_MS = 300 ms` 且已确认离线后，右内或右外任一探头压黑即进入 `START`，由 PID 继续纠偏。
4. 右转结束进入 START 后立即循迹，按 `COURSE_START_GUARD_MS` 屏蔽起点。1～4 号车初值依次为 3000、1500、400、200 ms，SEEK 搜线时间不计入。保护期结束时若仍压在横线上，当前帧即可参与起点判定。
5. 保护结束后，满足标志间隔条件时，五路同时全黑（`0x1F`）一帧即确认起点。起点无需先见普通线。右分支只计数，若已确认右分支，需与该事件间隔至少 150 ms 才能确认起点。右分支要求中间和右侧两路压黑（`COURSE_BRANCH_MASK = 0x1C`），左外为白。遇到宽线或分支时纠偏误差置零。

### 2. 绕圈与终点确认

`START → LAP → BAYS`

| 参数 | 当前值 | 作用 |
| --- | ---: | --- |
| `COURSE_MIN_LAP_MS` | 4000 ms | 从起点进入 LAP 后的最短有效时间，只在进入 LAP 时开始计时 |
| `COURSE_MARK_CONFIRM_MS` | 2 ms | 右分支及终点全黑的稳定确认时间 |
| `COURSE_MARK_RELEASE_MS` | 20 ms | 仅右分支和终点需要普通线稳定解锁 |
| `COURSE_MARK_GAP_MS` | 150 ms | 相邻有效标志的最小间隔 |

终点要求五路同时压黑（`0x1F`）。最短圈时后，恢复普通线并满足上述时序，首次有效全黑即进入 `BAYS`。部分横线和右分支不算终点。全黑次数累计已停用。

### 3. 终点防误计与右侧数库

`BAYS → SHIFT → DOCK`

- **排除终点尾沿。** 进入 `BAYS` 时尚未允许计数。全黑或再次出现横线会取消候选并锁定计数。恢复窄主线（`4`、`6` 或 `12`）连续 `GARAGE_BAY_RELEASE_MS = 20 ms` 后才解锁。
- **右外先触发，右内确认。** 左外为白、右外 PA0 见黑时开启 `GARAGE_EDGE_WINDOW_MS = 20 ms` 的窗口。右内 PA1 须在窗口内连续见黑 `GARAGE_EDGE_CONFIRM_MS = 2 ms`。两路无需全程重叠，PA1 单独先见黑不计数。
- **保持慢速。** 从确认终点的当帧开始，以 `COURSE_SLOW_SPEED` 为基准循迹。等待 PA1 确认期间保持前进。超时或左外压黑时取消候选，恢复窄主线后重新解锁。
- **库线间隔。** 相邻库线间隔小于 `GARAGE_BAY_GAP_MS = 150 ms` 时忽略过早的候选。确认目标库线后停止计数。

### 4. 前移、原地右转与停车

`SHIFT → DOCK → PARK → DONE`

四元素数组按 **1、2、3、4 号车** 排列。调试单车时只改对应项。

| 参数 | 1 号 | 2 号 | 3 号 | 4 号 |
| --- | ---: | ---: | ---: | ---: |
| `COURSE_BAY_ORDINALS`：目标库线序号 | 1 | 2 | 3 | 4 |
| `COURSE_ENTRY_OFFSET_MS` 确认后前移时间（ms） | 1080 | 780 | 730 | 950 |
| `COURSE_ENTRY_TURN_MS` 右转时间（ms） | 800 | 800 | 920 | 850 |

1. 确认目标库线后，左右轮以 `COURSE_SLOW_SPEED` 等速直行。
2. 出入库共用原地右转动作。入库时按 `COURSE_ENTRY_TURN_MS` 计时，到时结束右转。
3. 右转结束当帧开始判断库线。五路全黑（`0x1F`）立即进入 `DONE`，保持停车直到复位。其余情况按下表行驶，压线解除就恢复直行。

| 探头状态 | 动作 | 左轮 / 右轮 PWM |
| --- | --- | --- |
| 左外 PA2 黑、右外 PA0 白 | 向右纠偏 | 50 / 30 |
| 右外 PA0 黑、左外 PA2 白 | 向左纠偏 | 30 / 50 |
| 两外侧同色且五路未全黑 | 直行 | 40 / 40 |

`PARK` 没有定时停车。若持续收到有效采样但漏检库底全黑，小车会继续行驶。ADC 采样故障仍会触发 F7 停车。

## 速度速查

PWM 范围 −99～99，正值前进。循迹速度为纠偏前的基准 PWM。

| 参数 | 当前 PWM | 作用阶段 |
| --- | ---: | --- |
| `GARAGE_EXIT_APPROACH_PWM` | 50 | 出库直行及出库前移 |
| `GARAGE_EXIT_PIVOT_PWM` | 65 | 出入库原地右转，左 +65、右 −65 |
| `COURSE_SLOW_SPEED` | 40 | START 找起点、BAYS 找库、SHIFT 前移 |
| `COURSE_RUN_SPEED` | 50 | LAP 绕圈和 TRACK 独立循迹 |
| `COURSE_SEEK_RIGHT_BOOST` | 10 | SEEK 左轮保持当前阶段基础 PWM，右轮增加 10，最高 99 |
| `GARAGE_PARK_PWM` | 40 | PARK 库内直行 |
| `GARAGE_PARK_CORRECTION_PWM` | 10 | PARK 单侧压线时，该侧增加 10，另一侧减少 10 |

`START`、`LAP`、`BAYS` 普通巡线全白不足 `COURSE_LOSS_FILTER_MS = 300 ms` 时沿用上次纠偏；持续全白则向前微左转搜线，显示 `SEEK`，阶段计时暂停。重新见黑后恢复。库线候选确认窗口内允许短暂全白，不会中断确认。出库和 `SHIFT`、`DOCK`、`PARK` 不触发巡线左搜。

## 实车调试顺序

1. **核对传感器。** 给小车自身供电，在实际安装高度观察 OLED。各车阈值见 [config.h](modules/Inc/config.h)。ADC 值严格大于 `BLACK_THRESHOLD` 才判黑。入库停车使用五路判黑结果，`STOP_THRESHOLD` 仅用于额外的全黑候选信号。
2. **只测出库。** 设 `COURSE_ALLOW_LOCAL_START = 1`、`COURSE_TEST_STOP = 1`，只开一辆车，确认能在起点停车。测试模式不交棒。
3. **验证终点。** 保持允许本地启动，设 `COURSE_TEST_STOP = 2`，首次有效全黑后停车，不交棒。
4. **调入库。** 设 `COURSE_TEST_STOP = 0`，先看 G 是否对应车号，再校准前移和右转时间。确认左右压线时车头向库内回正，按需调整 `GARAGE_PARK_CORRECTION_PWM`，并验证库底能触发五路全黑停车。每轮试跑前复位。
5. **四车联调。** 确认车号、终点判定和逐车参数，设 `COURSE_ALLOW_LOCAL_START = 0`、`COURSE_TEST_STOP = 0`。先开启 2～4 号车，确认无线 `W` 和 `E0`，再长按 1 号车启动。

## OLED

固定四行显示，不再轮换页面。每约200ms刷新变化字符，OLED仍在低优先级任务中运行。

    C1 TX D E0 PARK
    0800 0840 0790
    0820 0810 S1 F1
    G1R--T01F0 K0457

五个ADC数字按车头视角从左到右排列，依次为左外、左内、中间、右内、右外。第2行放前3个，第3行放后2个。对应ADC通道是A2、A4、A3、A1、A0，范围0～4095。等待起步也能观察ADC。

| 字段 | 含义 |
| --- | --- |
| C1 | 当前固件车号 |
| RX / TX / ?X | 最近成功配置的无线模式为接收/发送/尚未成功配置。TX待机也显示TX，不表示持续发射 |
| W | 无线接力状态，I初始化、W等待、R已出库启动、T交棒中、D收到ACK交棒成功、F交棒失败 |
| E0 | 无线错误码 |
| 第一行最右侧 PARK | 车辆任务阶段，固定5字符 |
| 第三行 S / F | 起点 / 终点确认标志。初始为 S0 F0，确认起点后为 S1 F0，确认终点后为 S1 F1，保持至复位 |
| G1 | 过终点后确认的库线数 `course.bays`，与车号比较确定目标库 |
| R01 | 最近收到的原始字节，十六进制；R--为未收包 |
| T01 | 发送尝试次数，等待或不发送时为00 |
| 第四行 K0457 / W0457 | K 为按键启动，W 为无线启动。四位数字表示底盘启动到确认出库横线的毫秒数，尚未确认显示 ----。记录保持至复位，不包含可配置的前移时间。 |
| 第四行 F0 | 任务故障码，与第三行的终点标志独立。故障时第一行也会在无线状态位置显示编号，例如 `C2 RX F2E0 FAULT` |

全黑计数显示已停用。`G` 只显示库线数，原黑线总数 `course.line_count` 仍可在调试器查看。

| 显示 | 阶段 |
| --- | --- |
| WAIT | 等待起步 |
| EXIT | 出库找主线 |
| ALIGN | 确认主线后短暂直行 |
| TURN | 出库右转找线 |
| START | 找起点 |
| HOLD | 起点停车等待前车放行 |
| LAP | 绕圈 |
| BAYS | 终点后数库 |
| SHIFT | 前移到库中间 |
| DOCK | 入库右转 |
| PARK | 库内直行，外侧压线纠偏，五路全黑停车 |
| DONE | 完成停车 |
| SEEK | 丢线向前微左转搜线 |
| FAULT | 故障停车 |

F1为出库找线超时，F2为出库转向超时；动作故障F3为找起点超时、4绕圈超时、5找库超时、6为旧版丢线停车码（当前不再产生）、7ADC故障（F8 已停用）。无线错误E另算，1为SPI错误、2为非法状态、3为配置读回不符、4为地址不符、5为没ACK、6为发送超时。E3先确认小车自身电源开启。

故障与完成都保持停车，排查后复位。控制间隔仍可在调试器看track_period_us。OLED低优先级约200ms刷新，DMA驱动底盘目标200µs更新。

## 超时与验证范围

| 故障 | 参数 | 当前上限 |
| --- | --- | ---: |
| F1 出库找线 | `GARAGE_EXIT_TIMEOUT_MS` | 3000 ms |
| F2 出库转向找线 | `GARAGE_TURN_TIMEOUT_MS` | 3000 ms |
| F3 找起点 | `COURSE_START_SEARCH_MS` | 10000 ms |
| F4 绕圈 | `COURSE_LAP_TIMEOUT_MS` | 90000 ms |
| F5 找库 | `COURSE_GARAGE_SEARCH_MS` | 10000 ms |

当前比赛流程不触发超声波避障。没有编码器、陀螺仪或库内中心线，模拟测试不能验证实际转角、制动距离或漏检率。应在实际赛道、实际电量下复测。

## 构建和测试

以下为手动命令（Bash）。固件构建需要 CMake、Ninja 和 Arm GNU 工具链；主机状态机测试另需本机 GCC。默认构建目录为 `build/Debug`，分车构建通过 `-DRELAY_CAR_ID` 覆盖车号。

~~~bash
cmake --preset Debug
cmake --build --preset Debug
for id in 1 2 3 4; do
    cmake --preset Debug -B "build/relay-car$id" -DCMAKE_C_FLAGS="-DRELAY_CAR_ID=$id" || break
    cmake --build "build/relay-car$id" || break
done
gcc -std=c11 -Wall -Wextra -Werror -Imodules/Inc tests/test_course.c modules/Src/course.c -o /tmp/test_course
/tmp/test_course
~~~
