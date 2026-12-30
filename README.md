# STM32 四车接力与自动出入库

四辆车共用 STM32F103C8T6 + FreeRTOS 固件。车头朝向主线，出库后右转，沿赛道逆时针行驶。过终点后依次经过 1、2、3、4 号库，车号与目标库线序号一致。车辆原地右转后正向入库，不倒车。

**当前配置：1 号车，完整流程，允许本地启动。** 起点不计入终点次数。进入绕圈阶段满 4 秒后，**首次有效全黑** 即进入 `BAYS`。1 号车确认第 1 条库线后前移 500 ms，原地右转 550 ms，再以 PWM 45 前进，最长 2000 ms。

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

## 启动与交棒

- 1 号车长按 PC14 启动，低电平有效。`KEY_DEBOUNCE_MS = 30`，`KEY_HOLD_MS = 500`。
- 2～4 号车接收前车的 `0x01` 启动。当前 `COURSE_ALLOW_LOCAL_START = 1`，也可长按启动；正式接力改为 `0`，避免手动误启动。重复包不会让已起步车辆重新出发。
- `COURSE_TEST_STOP = 0` 时，1～3 号车在**确认起点时**向下一辆车发送启动指令，4 号车不发送。无线发送最多尝试 20 次，重试间隔 100 ms。当前没有“下一辆车到起点等待、前车过终点再放行”的第二次握手。

## 行驶与判线

### 1. 出库与找起点

`WAIT → EXIT → ALIGN → TURN → START`

1. 直行出库。左右最外侧和中心探头连续两帧压黑，确认主线（`COURSE_CROSS_MASK = 0x15`）。单个探头见黑不会触发右转。
2. 继续直行 `GARAGE_EXIT_ADVANCE_MS = 200 ms`，然后左轮 +75、右轮 −75 原地右转。出库不按固定角度计时结束。
3. 先检测到仅右侧见黑，再连续两帧检测到中心窄线（掩码 `4`、`6` 或 `12`），进入 `START`。全白或横线会清除右侧见线记录。
4. 沿主线寻找起点。起点用 `0x15` 判断，不要求五路全黑；右分支要求中间和右侧两路压黑（`COURSE_BRANCH_MASK = 0x1C`），左外为白。遇到宽线或分支时纠偏误差置零。

### 2. 绕圈与终点确认

`START → LAP → BAYS`

| 参数 | 当前值 | 作用 |
| --- | ---: | --- |
| `COURSE_MIN_LAP_MS` | 4000 ms | 从起点进入 LAP 后的最短有效时间，只在进入 LAP 时开始计时 |
| `COURSE_MARK_CONFIRM_MS` | 4 ms | 起点标志和终点全黑的稳定确认时间 |
| `COURSE_MARK_RELEASE_MS` | 20 ms | 回到普通线后重新允许计数所需的稳定时间 |
| `COURSE_MARK_GAP_MS` | 150 ms | 相邻有效标志的最小间隔 |

终点要求五路同时压黑（`0x1F`）。最短圈时后，恢复普通线并满足上述时序，首次有效全黑即进入 `BAYS`。部分横线和右分支不算终点。全黑次数累计已停用。

### 3. 终点防误计与右侧数库

`BAYS → SHIFT → DOCK`

- **排除终点尾沿。** 进入 `BAYS` 时尚未允许计数。全黑或再次出现横线会取消候选并锁定计数。恢复窄主线（`4`、`6` 或 `12`）连续 `GARAGE_BAY_RELEASE_MS = 20 ms` 后才解锁。
- **右外先触发，右内确认。** 左外为白、右外 PA0 见黑时开启 `GARAGE_EDGE_WINDOW_MS = 20 ms` 的窗口。右内 PA1 须在窗口内连续见黑 `GARAGE_EDGE_CONFIRM_MS = 2 ms`。两路无需全程重叠，PA1 单独先见黑不计数。
- **目标库提前撤销动力。** 若下一条就是目标库线，PA0 触发当帧左右输出归零，等待 PA1 确认；非目标库保持找库速度。超时或左外压黑则取消候选，不增加 G，恢复窄主线后重新解锁。输出归零不代表车身瞬间静止。
- **库线间隔。** 相邻库线间隔小于 `GARAGE_BAY_GAP_MS = 150 ms` 时忽略过早的候选，不重复计数。F8 已停用，前移期间再次确认库线不会故障停车，请核对 G 和实际转向位置。

### 4. 前移、原地右转与停车

`SHIFT → DOCK → PARK → DONE`

四元素数组按 **1、2、3、4 号车** 排列。调试单车时只改对应项。

| 参数 | 1 号 | 2 号 | 3 号 | 4 号 |
| --- | ---: | ---: | ---: | ---: |
| `COURSE_BAY_ORDINALS`：目标库线序号 | 1 | 2 | 3 | 4 |
| `COURSE_ENTRY_OFFSET_MS`：确认后前移时间（ms） | 500 | 300 | 300 | 300 |
| `COURSE_ENTRY_TURN_MS`：转 90° 的标定时间（ms） | 550 | 500 | 500 | 500 |
| `COURSE_ENTRY_ANGLE_DEG`：目标转角（°） | 90 | 90 | 90 | 90 |
| `COURSE_PARK_DRIVE_MS`：转完后最长前进时间（ms） | 2000 | 450 | 450 | 450 |

1. 确认目标库线后，以 `GARAGE_DRIVE_PWM` 直行补偿。前移时间为 0 时，确认当帧直接原地右转，不额外输出前进指令。
2. 入库和出库共用原地转向 PWM，但结束条件不同。入库按时间控制：`转向时长(ms) = (90°标定时间 × 目标角度 + 45) / 90`，整数除法取整。没有角度反馈，改变 PWM、电池或轮胎后要重新标定。
3. 转向结束当帧切换到 `GARAGE_PARK_PWM`。首次全白后才启用边线纠偏和库底判断，以免误把库口主线当成库底。单侧压黑时将靠线一侧提至 `GARAGE_PARK_OUTER_PWM`，向另一侧纠偏。
4. 中心见黑或左右两侧同时见黑时先停轮，持续 `GARAGE_PARK_STOP_MS = 4 ms` 后锁定停车，否则恢复前进。无论是否见过全白，达到 `COURSE_PARK_DRIVE_MS` 都会停车。**1 号车的 2000 ms 是上限，不是必须行驶的时间。** 若始终没有全白，边线和库底判断不会启用，应优先排查探头阈值和转向位置。

## 速度速查

PWM 范围 −99～99，正值前进。巡线表中列的是纠偏前的基准值，不是实测速度。**只想减小转完后入库的前冲，调 `GARAGE_PARK_PWM`，不要改 `GARAGE_SEARCH_PWM` 或巡线 PID。**

| 参数 | 当前 PWM | 作用阶段 |
| --- | ---: | --- |
| `GARAGE_EXIT_APPROACH_PWM` | 50 | 出库直行及出库前移 |
| `GARAGE_EXIT_PIVOT_PWM` | 75 | 出入库原地右转，左 +75、右 −75 |
| `COURSE_SLOW_SPEED` | 50 | START 找起点 |
| `COURSE_RUN_SPEED` | 55 | LAP 绕圈 |
| `COURSE_SEARCH_SPEED` | 50 | 丢线左搜，左 −50、右 +50 |
| `GARAGE_SEARCH_PWM` | 50 | BAYS 过终点后沿主线找库 |
| `GARAGE_DRIVE_PWM` | 50 | SHIFT 目标库线确认后、转弯前的直行补偿 |
| `GARAGE_PARK_PWM` | 45 | PARK 转弯后前进及纠偏时较慢的一侧 |
| `GARAGE_PARK_OUTER_PWM` | 75 | PARK 纠偏时靠近边线的一侧 |

`START`、`LAP`、`BAYS` 普通巡线全白不足 `COURSE_LOSS_FILTER_MS = 3 ms` 时沿用上次纠偏；持续全白则原地向左搜线，显示 `SEEK`，阶段计时暂停。重新见黑后恢复。库线候选确认窗口内允许短暂全白，不会中断确认。出库和 `SHIFT`、`DOCK`、`PARK` 不触发巡线左搜。

## 实车调试顺序

1. **核对传感器。** 给小车自身供电，在实际安装高度观察 OLED。`BLACK_THRESHOLD = 1600`，ADC 值严格大于它才判黑。`STOP_THRESHOLD = 1800` 用于额外的全黑候选信号，不是当前状态机的终点或库底判定阈值。
2. **只测出库。** 设 `COURSE_ALLOW_LOCAL_START = 1`、`COURSE_TEST_STOP = 1`，只开一辆车，确认能在起点停车。测试模式不交棒。
3. **验证终点。** 设 `COURSE_TEST_STOP = 2`，首次有效全黑后停车，不交棒。
4. **调入库。** 设 `COURSE_TEST_STOP = 0`，先看 G 是否对应车号，再依次校准前移、90° 转向、转后速度和停车上限。若提前停轮后 PA1 始终未压黑，检查两探头位置和确认窗口。若车轮低速停转，先确认电机起转所需的 PWM。每轮试跑前复位。
5. **四车联调。** 确认车号、终点判定和逐车参数，设 `COURSE_ALLOW_LOCAL_START = 0`、`COURSE_TEST_STOP = 0`。先开启 2～4 号车，确认无线 `W` 和 `E0`，再长按 1 号车启动。

## OLED

固定四行显示，不再轮换页面。每约200ms刷新变化字符，OLED仍在低优先级任务中运行。

    C1 TX D E0 PARK
    0800 0840 0790
    0820 0810
    G1 R-- T01 F0

五个ADC数字按车头视角从左到右排列，依次为左外、左内、中间、右内、右外。第2行放前3个，第3行放后2个。对应ADC通道是A2、A4、A3、A1、A0，范围0～4095。等待起步也能观察ADC。

| 字段 | 含义 |
| --- | --- |
| C1 | 当前固件车号 |
| RX / TX / ?X | 最近成功配置的无线模式为接收/发送/尚未成功配置。TX待机也显示TX，不表示持续发射 |
| W | 无线接力状态，I初始化、W等待、R已放行、T交棒中、D收到ACK交棒成功、F交棒失败 |
| E0 | 无线错误码 |
| 第一行最右侧 PARK | 车辆任务阶段，固定5字符 |
| G1 | 过终点后确认的库线数 `course.bays`，与车号比较确定目标库 |
| R01 | 最近收到的原始字节，十六进制；R--为未收包 |
| T01 | 发送尝试次数，等待或不发送时为00 |
| F0 | 任务故障码 |

全黑计数显示已停用。`G` 只显示库线数，原黑线总数 `course.line_count` 仍可在调试器查看。

| 显示 | 阶段 |
| --- | --- |
| WAIT | 等待起步 |
| EXIT | 出库找主线 |
| ALIGN | 确认主线后短暂直行 |
| TURN | 出库右转找线 |
| START | 找起点 |
| LAP | 绕圈 |
| BAYS | 终点后数库 |
| SHIFT | 前移到库中间 |
| DOCK | 入库右转 |
| PARK | 入库前进、边线纠偏和库底停车 |
| DONE | 完成停车 |
| SEEK | 丢线向左原地搜线 |
| FAULT | 故障停车 |

F1为出库找线超时，F2为出库转向超时；动作故障F3为找起点超时、4绕圈超时、5找库超时、6为旧版丢线停车码（当前不再产生）、7ADC故障（F8 已停用）。无线错误E另算，1为SPI错误、2为非法状态、3为配置读回不符、4为地址不符、5为没ACK、6为发送超时。E3先确认小车自身电源开启。

故障与完成都保持停车，排查后复位。控制间隔仍可在调试器看track_period_us。OLED低优先级约200ms刷新，DMA驱动底盘目标500µs更新。

## 超时与验证范围

| 故障 | 参数 | 当前上限 |
| --- | --- | ---: |
| F1 出库找线 | `GARAGE_EXIT_TIMEOUT_MS` | 3000 ms |
| F2 出库转向找线 | `GARAGE_TURN_TIMEOUT_MS` | 1200 ms |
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
