//====================================================================//
// 项目：Dual LED Flash（双路交替闪灯）—— 循环播放版本
// 主控：XC8P9525（DIP8/SOP8，OTP，1024×14bit ROM，48×8 RAM）
// 基础工程：2_XC8P9525_RTC中断
//
// 需求依据：01-需求/需求表 - 20261126.xlsx【01-循环播放版本】
//   本板没有晶振，时基只能用内部 RC，因此不保留外部晶振分支。
//   没有定时/常亮模式之分（4 脚不参与判断），6/7 脚一直 M1→M2 循环。
//
// ★ 本目录与 03-Source/dual-led-timing（6/18h 定时版本）共用 M1/M2 核心参数：
//   节拍数（M1_N / M2_N）、M2 PWM 参数、两个内联汇编块，改一处就要改两处，
//   否则两个版本的灯光节奏会不一致。
//--------------------------------------------------------------------//
// 一、引脚（物理脚号 ≠ P6x 编号）
//   1脚 VDD / 8脚 GND
//   2脚 P65 / 3脚 P64  → 悬空不用（本板无晶振）
//   4脚 P63  → 不参与功能判断（保留内部上拉，避免悬空）
//   5脚 P62  → 常亮 LED（经 100R 接 VCC，低电平点亮）
//   6脚 P61  → 交替 LED 通路 A
//   7脚 P60  → 交替 LED 通路 B
//
//   6脚与7脚之间为两颗反并联 LED：A≠B 才有电流，A==B 灯不亮。
//     P60 高 + P61 低 → A 路导通
//     P60 低 + P61 高 → B 路导通
//   两脚必须推挽输出（ODCR=0），驱动增强开到最大档（HDSxCR=0x55）。
//--------------------------------------------------------------------//
// 二、行为（对标实测）
//   时基  ：内部 RC，一拍 499.7ms（预分频 1:32、重装 0、122 次中断为一拍）
//   上电  ：延时一拍（≈500ms）后立即点亮第一路
//   M1    ：慢速交替，每拍换一路，直接交接无灭灯间隔，20 拍 ≈ 10s
//   M2    ：约 9.5k~19kHz 互补 PWM，占空比 2%到100% 线性三角扫描，
//           三角周期约 2.95s（单程 1.47s），峰顶 A 全开约 7.5ms，85 拍 ≈ 42.5s
//   循环  ：M1 → M2 → M1 … 共 105 拍 ≈ 52.5s，一直循环，无定时关闭
//   5 脚  ：工作期间一直点亮（低电平有效）
//   保护  ：连续 5 次"点亮后活不到 100ms"（电池带不动 LED 负载）
//           → 5/6/7 全灭 + 空跑，电压回升不恢复；
//           断电（VDD 到 0V）后再上电恢复正常（见第四节）
//--------------------------------------------------------------------//
// 三、烧录选项（必须在 XJIDE 中确认，否则现象完全不符）
//   振荡模式       = IRC 8MHz；Clocks 要与下面的 FCPU_MHZ 一致：
//                    4 Clocks → FCPU_MHZ=2（2MHz，PWM 约 9.5kHz）
//                    2 Clocks → FCPU_MHZ=4（4MHz，PWM 约 19kHz）
//   RTC            = 禁止 ★必须★（本板没有晶振！0.0.4 批量出问题时，烧的 .xbin
//                     实际是定时版（晶振版）的选项字，晶振脚 2/3 悬空却打开 LXT）
//   晶振脚内置电容  = 关闭（同上，板上没有晶振）
//   P63 端口       = GPIO（本版本不读 4 脚，但不要选 RST，避免误复位）
//   P6 上下拉控制  = 使能
//   低压复位       = 2.3V  ★必须★（2.0V 关机保护就是靠这一档触发的）
//   Clocks         = 4 Clocks（Fcpu=2MHz）：LVR 2.3V 档允许 Fcpu 0~4MHz
//   看门狗         = 禁止 ★必须★（WDT 复位会被误判成低压保护而永久锁死）
//   POWER          = HIGH（2026-12-01 需求方确认就用 HIGH，不用再改）
//====================================================================//
// 四、低压关机保护（需求 R-06「2.0V 关机保护」）
//   硬件限制：XC8P9525 没有 ADC、没有比较器、没有可读的低压标志，
//             唯一与电压有关的是 LVR（8 档：1.2/1.6/1.8/2.3/2.5/2.9/3.1/3.3V，
//             精度 ±0.2V，且是"复位"不是"关机"）。所以 2.0V 只能用 LVR 2.3V 兜底。
//
//   判据只有一条：连续 5 次"点亮后活不到 100ms"，就判定电池带不动 LED 负载。
//     电池耗尽：灯一亮，220mA 冲击把 VDD 拉到 2.3V 以下 → LVR 复位，
//               每次都是点亮后几十毫秒内夭折，5 次就判定；
//     正常使用：灯亮满 1 秒就把计数清零（能亮 1 秒就说明电池带得动负载），
//               所以按开关、上下电、触点抖动都不会把好板子锁死；
//     断电瞬间：VDD 从 3V 掉到 0V 的过程中会在 LVR 附近反复复位，
//               但这些复位一次都点不亮灯（g_low_vol_run 一直是 0），不算低压。
//
//   记录放在 SRAM（复位不清、只有真断电才丢），三个字节：
//     g_low_vol_sig = 0x5A 表示记录有效（再配合取值范围判断，冷启动误判约十万分之一）
//     g_low_vol_cnt = 连续低压次数 0..5
//     g_low_vol_run = 上次点亮后过了几个 tick（0 = 灯没点亮过，1..244）
//
//   上电判定（"连续"= 中间没有任何一次活够或没点亮，一旦出现就清零）：
//     计数满 5 次且 g_low_vol_run=0 → 直接保持全灭（电压没断就一直保护，不重写记录）；
//     0 < g_low_vol_run < 100ms     → 点亮后夭折，计数 +1；
//     其余全部情况（真断电、掉电抖动灯没亮、活过 100ms）→ 计数清零。
//   ★ 第一条不能省：空跑本身有约 1mA 负载，弱电池下很容易再触发一次 LVR 复位，
//     如果这时按"灯没亮就清零"处理，芯片会重新点亮 → 变成"闪 5 次、灭、再闪 5 次"。
//
//   判定为低压之后：5/6/7 全灭 + 空跑（不睡眠）。
//     空跑是为了让板上电容在真断电时几百毫秒内放到 0V，SRAM 里的计数随之消失，
//     下次上电就恢复正常；若用睡眠（1 微安），100 微法的电容能撑几十分钟以上，
//     会出现"断电再上电还是不亮"，被误当成程序问题。
//     空跑期间电压回升不会产生复位，所以"电压回升不允许开机"仍然满足。
//     代价：保护态约 1mA，电池会继续被抽一点（此时已判定电池报废，可接受）。
//====================================================================//
#include "XC8P9525.h"
#include "XJ_9525Define.h"

//==================== 版本 ====================//
// 仅用于标识，不参与任何逻辑，也不占用 ROM（未被引用）。
// 后缀 -loop = 纯交替循环版本；-timing = 6/18h 定时版本，两者不会混淆。
// 0.0.3-loop：新增低压关机保护（LVR 2.3V + SRAM 锁存）
// 0.0.4-loop：低压锁存改为"稳定运行 5s 后布防"（交付客户测试版，现场出现开不了机）
// 0.0.5-loop：低压判据改为"连续早夭才锁"，正常上下电不再被误锁
// 0.0.6-loop：低压判据简化为"连续 5 次点亮后活不到 100ms"，活满 1 秒即清零；
//             保护态由"睡眠"改为"全灭空跑"，真断电（0V）后能自动恢复
#define VERSION    "0.0.6-loop"

//==================== 编译开关 ====================//
// 指令周期频率，必须与烧录选项【Clocks】对应，否则 PWM 载波和 M2 扫描速度会差 2 倍：
//   Clocks = 4 Clocks  ->  FCPU_MHZ = 2   （IRC 8MHz / 4 = 2MHz）
//   Clocks = 2 Clocks  ->  FCPU_MHZ = 4   （IRC 8MHz / 2 = 4MHz，软件 PWM 能到约 19kHz）
#define FCPU_MHZ      2

//==================== 时基（内部 RC）====================//
// 本板没有晶振，TCC 时钟固定取指令周期，预分频 1:32，重装 0 -> 256 计数
//   主频 2MHz：62.5kHz x 256 = 4.096ms/次，122 次中断 = 一拍 499.7ms
//   主频 4MHz：125kHz  x 256 = 2.048ms/次，244 次中断 = 一拍 499.7ms
// 分频次数由 FCPU_MHZ 自动派生，改烧录 Clocks 时不用手改这里。
#define CONT_INIT        0x04    // PSR=100 1:32
#define TCC_RELOAD       0       // 256 计数
#define TICKS_PER_BEAT   (122 * FCPU_MHZ / 2)

//==================== 节拍参数（1 拍 ≈ 500ms）====================//
#define M1_N       20                    // M1：20 拍 ≈ 10s（实测 10.02s）
#define M2_N       85                    // M2：85 拍 ≈ 42.5s（实测 42.64s）
#define CYCLE_N    (M1_N + M2_N)         // 一个循环 105 拍 ≈ 52.5s（实测 52.66s）

//==================== M2 软件 PWM 参数 ====================//
// 一个 PWM 周期切成 50 份：A 路 g_d 份 + B 路 g_e 份（g_d+g_e 恒为 M2_UNIT）
#define M2_UNIT     50         // 每周期 50 个时间单位
#define M2_DUTY_MAX 49         // A 路最大 49 份（B 至少留 1 份）
#define PWM_TCY     211        // 一个 PWM 周期的指令周期数，见 file_m2_block 的周期账
#define M2_STEP     (unsigned int)(30400UL * FCPU_MHZ / PWM_TCY)   // 一级驻留 30.4ms
#define M2_PEAK     (unsigned int)(7500UL  * FCPU_MHZ / PWM_TCY)   // 峰顶保持 7.5ms
#define M2_CHUNK    32         // 每个汇编块包含的周期数，越小模式切换越快

//==================== 端口定义 ====================//
#define LED_A      PORT6_0     // 7脚：交替通路 A
#define LED_B      PORT6_1     // 6脚：交替通路 B
#define LED_C      PORT6_2     // 5脚：常亮 LED

//==================== 低压保护 ====================//
#define LOW_VOL_SIG        0x5A   // 记录有效标记（配合取值范围，冷启动误判约十万分之一）
#define LOW_VOL_MAX        5      // 连续这么多次"点亮后活不到 100ms"就判定电池带不动负载
#define LOW_VOL_SHORT_TICK 25     // 点亮后不足这么多 tick（25 x 4.096ms ≈ 100ms）算一次低压
#define LOW_VOL_OK_TICK    244    // 点亮后活到这么多 tick（≈1 秒）就把计数清零

volatile unsigned char g_low_vol_sig;   // = LOW_VOL_SIG 时，下面两个数才有效
volatile unsigned char g_low_vol_cnt;   // 连续低压次数 0..LOW_VOL_MAX
volatile unsigned char g_low_vol_run;   // 点亮后过了几个 tick（0 = 灯还没点亮）

//==================== 全局变量 ====================//
volatile unsigned char g_osc_ok;        // 首个中断到来后置 1（时基已工作）
volatile unsigned int  g_beat_ticks;    // 本拍内已过的 tick 数（必须 16 位）
volatile unsigned char g_cyc;           // 循环内拍序号 1..CYCLE_N
volatile unsigned char g_out;           // M1 相位：1=A 路，0=B 路
volatile unsigned char g_m2on;          // 1=主循环需执行 M2 扫描

// 下面 4 个变量被内联汇编直接读写，必须保持 volatile
volatile unsigned char g_d;       // A 路单位数
volatile unsigned char g_e;       // B 路单位数
volatile unsigned char g_cnt;     // 汇编延时循环计数器
volatile unsigned char g_nb;      // 汇编块内剩余的 PWM 周期数

//==================== 函数声明 ====================//
void file_low_vol_halt(void);
void file_init(void);
void file_startup_delay(void);
void file_m1_out(void);
void file_m2_run(void);
void file_m2_block(void);
void file_m2_peak_block(void);
unsigned char file_m2_hold(unsigned int n);
unsigned char file_m2_peak_run(void);

//====================================================================//
// 主程序
//====================================================================//
void main(void)
{
    unsigned char cnt = 0;         // 默认按"记录无效"处理，= 真断电后的第一次上电

    // ---- 低压计数：读上一轮留下的记录（SRAM 只有真断电才丢）----
    // 记录有效（标记对、次数没越界）才继续往下判断
    if((g_low_vol_sig == LOW_VOL_SIG) && (g_low_vol_cnt <= LOW_VOL_MAX))
    {
        if((g_low_vol_cnt >= LOW_VOL_MAX) && (g_low_vol_run == 0))
        {
            // 上次已经有结论：只要电压没断就一直保持全灭（不能再清计数，否则
            // 空跑期间一旦 LVR 复位就会重新点亮 → 变成"闪 5 次、灭、再闪 5 次"）
            // 同时要求 run=0：程序自己写的保护记录一定是 run=0，加上这一条，
            // 冷启动时 SRAM 随机值凑巧命中"满 5 次"的概率降到约百万分之一。
            file_low_vol_halt();
        }
        else if((g_low_vol_run > 0) && (g_low_vol_run < LOW_VOL_SHORT_TICK))
        {
            cnt = g_low_vol_cnt + 1;   // 上次点亮后不到 100ms 就复位：算一次连续低压
        }
        // 其它情况（灯没点亮 = 掉电抖动，或活过了 100ms）保持 cnt = 0
    }

    // 写回记录：先作废标记，万一写到一半掉电也不会留下假记录
    g_low_vol_sig = 0x00;
    g_low_vol_cnt = cnt;
    g_low_vol_run = 0;
    g_low_vol_sig = LOW_VOL_SIG;

    // 连续 LOW_VOL_MAX 次低压 → 电池带不动负载，全灭 + 空跑（不返回）
    if(cnt >= LOW_VOL_MAX)
    {
        file_low_vol_halt();
    }

    file_init();                   // 端口 + 时基 + 变量清零

    // 开机延时一拍（≈500ms），延时期间灯全灭
    file_startup_delay();

    // 延时结束的这一拍直接算作 M1 的第 1 拍：开机 ≈500ms 立即点亮 A 路。
    g_cyc = 1;
    g_out = 1;
    file_m1_out();
    LED_C = 0;                     // 5 脚低电平点亮，常亮灯同步开始工作
    g_low_vol_run = 1;             // 灯已点亮：从这里开始由 ISR 数 tick

    EI();                          // 开总中断，此后节拍由 ISR 驱动

    while(1)
    {
        if(g_m2on)
        {
            file_m2_run();         // M2：阻塞执行占空比扫描，直到 g_m2on 被清 0
            file_m1_out();         // 清掉残余 PWM 状态，按当前 M1 相位重刷引脚
        }
        else
        {
            NOP();                 // M1：输出完全由 ISR 维护
        }
    }
}

//====================================================================//
// 低压保护：关全部外设 + 全部输出熄灭，然后原地空跑（不睡眠）
//   5/6/7 全灭：P62 输出高（常亮灯低电平有效）；P60/P61 同为低（A==B 无电流）
//   中断全部关闭、TCC 停掉 → 不会再翻引脚，也不会被时基叫醒
//
//   ★ 为什么空跑而不是 SLEEP：
//     SLEEP 只有 1 微安，板上 100 微法的电容要几十分钟才放到 0V，计数器一直留着，
//     客户"断电再上电"可能仍是不亮，被当成程序问题。
//     空跑约 1mA，真断电时电容几百毫秒就放完，计数随 SRAM 一起消失，
//     下次上电自然恢复正常；而电压回升本身不产生复位，所以"回升不许开机"仍成立。
//====================================================================//
void file_low_vol_halt(void)
{
    DI();                          // 关总中断
    IOCP_W(WDTCR, 0x00);           // 关看门狗
    IOCP_W(IMR,   0x00);           // 关全部中断源
    ISR = 0x00;                    // 清全部中断标志
    CPUCON = 0x00;                 // TCCWE=0：停掉 TCC
    IOCP_W(P6CR,  0x38);           // P65/P64/P63 输入；P62/P61/P60 输出
    IOCP_W(ODCR,  0x00);           // 推挽
    IOCP_W(HDS0CR,0x55);           // 驱动能力保持最大档（与正常工作时一致）
    IOCP_W(HDS1CR,0x55);
    IOCP_W(HDS2CR,0x55);
    IOCP_W(PHCR,  0xFF);           // 上拉全部关闭，避免漏电
    IOCP_W(PDCR,  0xFF);           // 下拉全部关闭

    LED_A = 0;                     // 6/7 同低 → 反并联灯不亮
    LED_B = 0;
    LED_C = 1;                     // 5 脚高 → 常亮灯灭

    while(1)
    {
        NOP();                     // 空跑：保持 ~1mA，等真断电把 SRAM 计数清掉
    }
}


//====================================================================//
// 端口与时基初始化
//====================================================================//
void file_init(void)
{
    IOCP_W(WDTCR, 0x00);           // 关看门狗；关 P60 外部中断；PWM1/2/3 映射 P62/P61/P60
    IOCP_W(P6CR,  0x38);           // P65/P64/P63 输入；P62/P61/P60 输出
    IOCP_W(ODCR,  0x00);           // 全部推挽，禁止开漏
    IOCP_W(HDS0CR,0x55);           // P60 灌/拉电流最大档（220mA / 210mA）
    IOCP_W(HDS1CR,0x55);           // P61 最大档（215mA / 220mA）
    IOCP_W(HDS2CR,0x55);           // P62 最大档（210mA / 225mA）
    IOCP_W(PHCR,  0xF7);           // 仅 P63 上拉使能（4 脚不用，上拉避免悬空）
    IOCP_W(PDCR,  0xFF);           // P63..P60 下拉全部禁止
    IOCP_W(PHDCR, 0xFF);           // P65/P64 下拉禁止

    LED_A = 0;                     // 6/7 两脚同低，灯不亮
    LED_B = 0;
    LED_C = 1;                     // 5 脚低电平点亮，上电先输出高 = 灭

    // 全部全局变量显式清零（udata 不保证上电为 0）
    g_beat_ticks = 0;
    g_cyc        = 0;
    g_out        = 0;
    g_m2on       = 0;
    g_osc_ok     = 0;
    g_d          = 1;
    g_e          = M2_UNIT - 1;
    g_cnt        = 0;
    g_nb         = 0;

    // 时基：按手册要求，切换 PSR 前先关 WDT
    IOCP_W(WDTCR, 0x00);
    CONTW(CONT_INIT);              // PSR 设定（RTCS=0，取指令周期）
    TCC = TCC_RELOAD;              // 重装（同时清预分频器）

    ISR    = 0x00;                 // 清全部中断标志
    IOCP_W(IMR, 0x01);             // 只使能 TCC 溢出中断
}

//====================================================================//
// 上电延时一拍（≈500ms），延时期间灯全灭
//   延时由 TCC 硬件产生，不是软件空循环，真实耗时就是一次拍长。
//====================================================================//
void file_startup_delay(void)
{
    g_osc_ok     = 0;
    g_beat_ticks = 0;

    EI();
    while(g_osc_ok == 0)
    {
        NOP();
    }
    DI();

    // 延时结束，计时从此刻重新开始
    g_beat_ticks = 0;
    TCC          = TCC_RELOAD;
    ISR          = 0x00;
}

//====================================================================//
// 按 g_out 输出 M1 相位（先关旧路再开新路，避免两脚同时为高）
//====================================================================//
void file_m1_out(void)
{
    if(g_out)
    {
        LED_B = 0;
        LED_A = 1;                 // A 路
    }
    else
    {
        LED_A = 0;
        LED_B = 1;                 // B 路
    }
}

//====================================================================//
// M2 单块互补 PWM（g_nb 个周期，占空比由 g_d/g_e 决定）
//
// 周期账（假设 JMP 与条件跳转 2 Tcy，其余 1 Tcy；Tcy = 1/FCPU）
//   置 A 高 B 低         2
//   MOV d 到延时计数     2
//   A 段延时             4*d - 1
//   置 A 低 B 高         2
//   MOV e 到延时计数     2
//   B 段延时             4*e - 1
//   块计数 + 跳回        5
//   ------------------------------------------------
//   合计 4*(d+e) + 11 = 211 Tcy
//     FCPU=4MHz 时约 52.8us（19kHz）；FCPU=2MHz 时约 105.5us（9.5kHz）
//
//   A 高时间 = 4*d + 3，占空比 = (4*d+3)/211
//     d=1  得 3.3%（谷底，目标 2%）
//     d=49 得 93.9%（峰顶前，其余由峰顶全开块补到 100%）
//   注：若示波器实测周期与 211 Tcy 折算值明显不符，说明 JMP/skip 周期数假设不对，
//       只需把 M2_STEP / M2_PEAK 按实测值等比缩放，占空比比例不受影响。
//====================================================================//
void file_m2_block(void)
{
    __asm__(
"Lm2a:\n"
" BTS _PORT6bits,0\n"      // P60=1，A 路开始
" BTC _PORT6bits,1\n"      // P61=0
" MOV A,_g_d\n"
" MOV _g_cnt,A\n"
"Lm2a1:\n"
" NOP\n"
" DJ _g_cnt\n"
" JMP Lm2a1\n"
" BTC _PORT6bits,0\n"      // P60=0
" BTS _PORT6bits,1\n"      // P61=1，B 路开始
" MOV A,_g_e\n"
" MOV _g_cnt,A\n"
"Lm2b1:\n"
" NOP\n"
" DJ _g_cnt\n"
" JMP Lm2b1\n"
" DEC _g_nb\n"             // 块内周期计数减一
" JBTC STATUS,2\n"         // Z=0（未到 0）则跳过出口
" JMP Lm2end\n"
" JMP Lm2a\n"
"Lm2end:\n"
    );
}

//====================================================================//
// M2 峰顶：A 路 100% 全开、B 路全关，保持 g_nb 个周期
//   周期账：4 + (4*50 - 1) + 5 = 208 Tcy，约 52us
//====================================================================//
void file_m2_peak_block(void)
{
    __asm__(
"Lm2p:\n"
" BTS _PORT6bits,0\n"
" BTC _PORT6bits,1\n"
" MOV A,@0x32\n"           // 50 份，整个周期都给 A
" MOV _g_cnt,A\n"
"Lm2p1:\n"
" NOP\n"
" DJ _g_cnt\n"
" JMP Lm2p1\n"
" DEC _g_nb\n"
" JBTC STATUS,2\n"
" JMP Lm2pE\n"
" JMP Lm2p\n"
"Lm2pE:\n"
    );
}

//====================================================================//
// 以当前占空比保持 n 个 PWM 周期；g_m2on 被清 0 时立刻返回 0
//====================================================================//
unsigned char file_m2_hold(unsigned int n)
{
    unsigned char k;

    while(n)
    {
        if(g_m2on == 0) return 0;
        k = (n > M2_CHUNK) ? M2_CHUNK : (unsigned char)n;
        g_nb = k;
        file_m2_block();
        n -= k;
    }
    return g_m2on;
}

//====================================================================//
// 峰顶全开保持 M2_PEAK 个周期
//====================================================================//
unsigned char file_m2_peak_run(void)
{
    unsigned int  n;
    unsigned char k;

    n = M2_PEAK;
    while(n)
    {
        if(g_m2on == 0) return 0;
        k = (n > M2_CHUNK) ? M2_CHUNK : (unsigned char)n;
        g_nb = k;
        file_m2_peak_block();
        n -= k;
    }
    return g_m2on;
}

//====================================================================//
// M2 主流程：三角扫描 2% 到 100%（峰顶全开）再回到 2% …
//   单程 48 级 × M2_STEP 周期 约 1.46s，三角周期约 2.92s（M2_STEP 已按 FCPU 折算）
//====================================================================//
void file_m2_run(void)
{
    unsigned char d;

    g_d = 1;                       // 谷底 2%
    g_e = M2_UNIT - 1;
    if(file_m2_hold(M2_STEP) == 0) return;

    while(g_m2on)
    {
        // 上升：2% 到 98%
        for(d = 2; d <= M2_DUTY_MAX; d++)
        {
            g_d = d;
            g_e = M2_UNIT - d;
            if(file_m2_hold(M2_STEP) == 0) return;
        }

        // 峰顶：A 全开 7.5ms
        if(file_m2_peak_run() == 0) return;

        // 下降：98% 回到 2%
        for(d = (M2_DUTY_MAX - 1); d >= 2; d--)
        {
            g_d = d;
            g_e = M2_UNIT - d;
            if(file_m2_hold(M2_STEP) == 0) return;
        }

        g_d = 1;
        g_e = M2_UNIT - 1;
        if(file_m2_hold(M2_STEP) == 0) return;
    }
}

//====================================================================//
// TCC 中断服务程序：凑满 TICKS_PER_BEAT 次中断即为一拍（RC 时基 122 次 = 499.7ms）
//   M1/M2 循环全部在此推进
//   注意：清中断标志必须整字节写（不能用 BTC / AND）
//====================================================================//
void int_isr(void) __interrupt
{
    __asm__("org 0x08");
    PUSH(_A_BUFF,_R3_BUFF);

    if(TCIF)
    {
        ISR = 0xFE;                // 清 TCIF
        TCC = TCC_RELOAD;          // 重装，同时清预分频器

        // 记录"点亮后过了几个 tick"（每个 4.096ms），饱和在 LOW_VOL_OK_TICK。
        // 灯没点亮时 g_osc_ok=0，g_low_vol_run 保持 0，以此区分"掉电抖动"和"点亮后夭折"。
        // 活满 1 秒说明电池带得动负载，把低压计数清零。
        if(g_osc_ok != 0)
        {
            if(g_low_vol_run < LOW_VOL_OK_TICK)
            {
                g_low_vol_run++;
                if(g_low_vol_run >= LOW_VOL_OK_TICK) g_low_vol_cnt = 0;
            }
        }

        g_beat_ticks++;
        if(g_beat_ticks >= TICKS_PER_BEAT)
        {
            g_beat_ticks = 0;

            if(g_osc_ok == 0)
            {
                g_osc_ok = 1;          // 第一拍已到，上电延时结束
            }
            else
            {
                g_cyc++;
                if(g_cyc > CYCLE_N) g_cyc = 1;

                if(g_cyc <= M1_N)
                {
                    // M1：每拍翻转一次，两路直接交接
                    g_m2on = 0;
                    g_out ^= 1;
                    if(g_out)
                    {
                        LED_B = 0;
                        LED_A = 1;
                    }
                    else
                    {
                        LED_A = 0;
                        LED_B = 1;
                    }
                }
                else
                {
                    // M2：交给主循环做软件 PWM
                    g_m2on = 1;
                }
            }
        }
    }

    POP(_A_BUFF,_R3_BUFF);
}
