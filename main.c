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
//   保护  ：连续 5 次上电都活不过 2 秒（电池带不动 LED 负载）→ 5/6/7 全灭 + 睡眠，
//           电压回升也不恢复；用户按开关/拔电池再来电则正常开机（见第四节）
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
//   ★ 0.0.3/0.0.4 的判据作废（"稳定 5s 后布防 → 此后任何一次复位都永久锁死"）：
//     机械拨动开关的触点抖动、LED 220mA 冲击把 VDD 瞬间拉到 2.3V 以下、静电干扰，
//     全都表现为 LVR 复位，但它们都不是"电池耗尽"。0.0.4 一律锁死 + SLEEP，
//     SLEEP 电流只有微安级，断电后 VDD 靠电容放电极慢，SRAM 里的标记很久不消失，
//     于是出现"有概率开不了机 / 按开关也不恢复"的现场问题。
//
//   0.0.5 判据改为【连续早夭才锁】：不看单次复位，只看"连续几次上电都活不过 2 秒"。
//     电池耗尽时：LED 一亮 → 大电流冲击把 VDD 拉到 2.3V 以下 → LVR 复位
//                 → 又上电 → 又亮 → 又被拉死 …… 每次都在 1 拍内夭折；
//     正常上下电时：上一次运行早就活了十几秒以上，计数直接清零。
//     所以：按开关、拔电池、触点抖动、偶发一次冲击，都不会把好板子锁死；
//           连续 VP_BAD_LIMIT(5) 次都没活过 VP_STAGE_OK(4 拍≈2s)，才判定带不动负载。
//
//   SRAM 记录（LVR 复位不清，真断电才丢，所以它记着"上一次运行的情况"）：
//     g_vr_sig/g_vr_inv/g_vr_chk = 0xA5/0x5A/0x3C 三字节标记
//                                 （冷启动随机值同时命中约 1/2^24，可忽略）
//     g_vr_stage = 本次运行已经活过几拍（饱和在 VP_STAGE_OK）
//     g_vr_bad   = 连续"早夭"次数
//   上电判定：
//     标记对不上（真断电）          → 视为冷启动，g_vr_bad 归零；
//     标记对得上且 stage <  4 拍    → 上一次是被拉死的，g_vr_bad + 1；
//     标记对得上且 stage >= 4 拍    → 上一次活够了，视为用户正常关机，g_vr_bad 归零。
//
//   进入保护：5/6/7 全灭 + SLEEP（中断源全关，只有复位能醒）。
//     睡之前先把记录改成"上一次活够了"，这样用户按开关/拔电池后一定能正常开机；
//     而电压回升（LED 已全灭、负载已断）本身不会产生复位，所以
//     "电源不断、电压恢复到 2.0V 以上也不许开机"这一条仍然满足。
//====================================================================//

#include "XC8P9525.h"
#include "XJ_9525Define.h"

//==================== 版本 ====================//
// 仅用于标识，不参与任何逻辑，也不占用 ROM（未被引用）。
// 后缀 -loop = 纯交替循环版本；-timing = 6/18h 定时版本，两者不会混淆。
// 0.0.3-loop：新增低压关机保护（LVR 2.3V + SRAM 锁存）
// 0.0.4-loop：低压锁存改为"稳定运行 5s 后布防"（交付客户测试版，现场出现开不了机）
// 0.0.5-loop：低压判据改为"连续早夭才锁"，正常上下电不再被误锁
#define VERSION    "0.0.5-loop"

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

//==================== 低压关机保护 ====================//
// 这几个变量是"上一次运行的情况"的记录，必须在 file_vr_save() 写新记录之前读出来
#define VR_SIG       0xA5      // 记录有效标记 1
#define VR_INV       0x5A      // 记录有效标记 2
#define VR_CHK       0x3C      // 记录有效标记 3（冷启动随机同时命中约 1/2^24）

// 活满这么多拍（≈2s）就算"上一次是正常运行"，复位按正常断电处理
#define VP_STAGE_OK      4
// 连续这么多次都没活过 VP_STAGE_OK 拍 → 电池带不动负载，全灭 + 睡眠
#define VP_BAD_LIMIT     5

volatile unsigned char g_vr_sig;      // = VR_SIG
volatile unsigned char g_vr_inv;      // = VR_INV
volatile unsigned char g_vr_chk;      // = VR_CHK
volatile unsigned char g_vr_bad;      // 连续"早夭"次数
volatile unsigned char g_vr_stage;    // 本次运行已活过几拍（饱和在 VP_STAGE_OK）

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
unsigned char file_vr_read(void);
void file_vr_save(unsigned char bad);
void file_vprot_halt(void);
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
    unsigned char bad;

    // 先读上一次运行留下的记录（读出后由 file_vr_save 写成本次的，所以顺序不能反）
    bad = file_vr_read();
    file_vr_save(bad);             // 把记录写回去（后面要一直维护它）

    // 连续 VP_BAD_LIMIT 次上电都活不过 VP_STAGE_OK 拍 → 电池带不动负载
    if(bad >= VP_BAD_LIMIT)
    {
        file_vprot_halt();         // 全灭 + 睡眠，不返回
    }

    file_init();                   // 端口 + 时基 + 变量清零

    // 开机延时一拍（≈500ms），延时期间灯全灭
    file_startup_delay();

    // 延时结束的这一拍直接算作 M1 的第 1 拍：开机 ≈500ms 立即点亮 A 路。
    g_cyc = 1;
    g_out = 1;
    file_m1_out();
    LED_C = 0;                     // 5 脚低电平点亮，常亮灯同步开始工作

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
// 读上一次运行留下的 SRAM 记录，返回"连续早夭次数"
//   必须在 file_vr_save() 之前调用，否则记录已被本次的新值覆盖
//   冷启动（真断电）返回 0；早夭一次返回 +1；上一次活够了返回 0
//====================================================================//
unsigned char file_vr_read(void)
{
    unsigned char bad;

    if(g_vr_sig != VR_SIG) return 0;   // 三字节标记任一不符 = 真断电，冷启动
    if(g_vr_inv != VR_INV) return 0;
    if(g_vr_chk != VR_CHK) return 0;

    if(g_vr_stage >= VP_STAGE_OK)      // 上一次活够了：用户正常关机/按开关
    {
        return 0;
    }

    bad = g_vr_bad;                    // 上一次没活过 2s：被低压掐断
    if(bad < 0xFF) bad++;
    return bad;
}

//====================================================================//
// 写 SRAM 记录（新的一轮运行从 0 拍开始）
//   chk 先置无效再最后写回，万一写到一半掉电，记录作废 = 按冷启动处理，不会误锁
//====================================================================//
void file_vr_save(unsigned char bad)
{
    g_vr_chk   = 0x00;
    g_vr_bad   = bad;
    g_vr_stage = 0;
    g_vr_inv   = VR_INV;
    g_vr_sig   = VR_SIG;
    g_vr_chk   = VR_CHK;
}

//====================================================================//
// 低压保护停机：关全部外设 + 全部输出熄灭，然后进入睡眠
//   5/6/7 全灭：P62 输出高（常亮灯低电平有效）；P60/P61 同为低（A==B 无电流）
//   中断全部关闭、看门狗关闭 → SLEEP 之后只有复位能把芯片叫醒
//   睡之前把记录改成"上一次活够了"：用户按开关/拔电池再来电时按正常开机处理
//====================================================================//
void file_vprot_halt(void)
{
    g_vr_bad   = 0;                // 这次保护不算早夭
    g_vr_stage = 0xFF;             // 0xFF >= VP_STAGE_OK：下次复位视为正常上下电

    DI();                          // 关总中断
    IOCP_W(WDTCR, 0x00);           // 关看门狗
    IOCP_W(IMR,   0x00);           // 关全部中断源
    ISR = 0x00;                    // 清全部中断标志
    CPUCON = 0x00;                 // TCCWE=0：停掉 TCC，杜绝休眠被时基唤醒
    IOCP_W(P6CR,  0x38);           // P65/P64/P63 输入；P62/P61/P60 输出
    IOCP_W(ODCR,  0x00);           // 推挽
    IOCP_W(HDS0CR,0x55);           // 驱动能力保持最大档（与正常工作时一致）
    IOCP_W(HDS1CR,0x55);
    IOCP_W(HDS2CR,0x55);
    IOCP_W(PHCR,  0xFF);           // 上拉全部关闭，避免锁死期间漏电
    IOCP_W(PDCR,  0xFF);           // 下拉全部关闭

    LED_A = 0;                     // 6/7 同低 → 反并联灯不亮
    LED_B = 0;
    LED_C = 1;                     // 5 脚高 → 常亮灯灭

    while(1)
    {
        SLEEP();                   // 无中断源，不会再醒；万一醒来也继续全灭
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

        g_beat_ticks++;
        if(g_beat_ticks >= TICKS_PER_BEAT)
        {
            g_beat_ticks = 0;

            // 记录"本次运行已经活过几拍"：饱和在 VP_STAGE_OK。
            // 它在每拍都刷新，所以任何时刻被 LVR 复位，RAM 里都是最新值
            if(g_vr_stage < VP_STAGE_OK) g_vr_stage++;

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
