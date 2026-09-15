#!/usr/bin/env python3
"""开机"应用中心"的硬件底座：把器件配置控制器的 CBSEL/CONFIG 暴露给 CPU。

改三个文件（board/rtl 是编译源，根 rtl/ 是同步副本）：
  1) blit_dma_v2.v      加 BOOT 寄存器（0xb4）
  2) ddr3_example_top.v 顶层端口 cfg_CBSEL/cfg_CONFIG/cfg_ENA/cfg_ERROR + 接到引擎实例
  3) riscv_hdmi.peri.xml 打开 Remote Update（is_remote_update_enable=true），
                        配置控制器时钟用 core_clk

寄存器契约（写 0xb4，bits[31:16] 必须是 0xB007，否则忽略，防误写）：
  bit[1:0] = cfg_CBSEL  —— 要加载的 Flash 镜像号（0..3）
  bit8     = cfg_CONFIG —— 1 = 拉高触发器件自我重配置（电平保持；重配置整片复位）
读 0xb4：bit[1:0]=当前 CBSEL, bit8=CONFIG 电平, bit9=cfg_ERROR（低有效，1=正常）
"""
import io
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def load(path):
    raw = open(path, 'rb').read()
    return raw.decode('utf-8'), (b'\r\n' in raw)


def save(path, text, crlf):
    data = text.replace('\n', '\r\n').encode('utf-8') if crlf else text.encode('utf-8')
    open(path, 'wb').write(data)


def patch(path, edits, sentinel=None):
    text, crlf = load(path)
    if sentinel and sentinel in text:
        print("skip (already patched) %s" % os.path.relpath(path, ROOT))
        return
    # 源文件换行风格不一致（有的 LF 有的 CRLF）：统一成 LF 做匹配，保存时还原
    text = text.replace('\r\n', '\n')
    for old, new in edits:
        n = text.count(old)
        if n != 1:
            raise SystemExit("!! %s: 期望 1 处匹配，实际 %d 处:\n%s" % (path, n, old[:120]))
        text = text.replace(old, new)
    save(path, text, crlf)
    print("patched %s" % os.path.relpath(path, ROOT))


# ---------------------------------------------------------------- blit_dma_v2.v
BLIT_EDITS = [
    # 1) 端口
    (
        """ output wire pready, pslverror, irq,
 output wire [31:0] m_awaddr,""",
        """ output wire pready, pslverror, irq,
 // —— 开机"应用中心"：把器件配置控制器暴露给 CPU ——
 // 写 0xb4（bits[31:16]=0xB007）: bit[1:0]=cfg_CBSEL 目标镜像号, bit8=1 拉高
 // cfg_CONFIG 让 FPGA 从 SPI Flash 自我重配置到该镜像。i_cfg_error_n 是配置
 // 控制器的 cfg_ERROR（低有效，1=正常），只做回读诊断。
 output wire [1:0] o_boot_cbsel,
 output wire       o_boot_config,
 input  wire       i_cfg_error_n,
 output wire [31:0] m_awaddr,""",
    ),
    # 2) 寄存器
    (
        """reg [31:0] cfg_flags;          // bit0 = affine 源坐标 wrap（平铺）
reg [31:0] desc_base, desc_count;""",
        """reg [31:0] cfg_flags;          // bit0 = affine 源坐标 wrap（平铺）
// 应用中心：选定的启动镜像号 + 重配置触发电平（见 0xb4 写译码）
reg [1:0] boot_cbsel;
reg       boot_config;
assign o_boot_cbsel  = boot_cbsel;
assign o_boot_config = boot_config;
reg [31:0] desc_base, desc_count;""",
    ),
    # 3) 写译码
    (
        """    16'ha8: begin ext_enable<=pwdata[2:0];tex_valid<=0;large_valid<=0;tex_replace<=0;end""",
        """    16'ha8: begin ext_enable<=pwdata[2:0];tex_valid<=0;large_valid<=0;tex_replace<=0;end
    // 应用中心：选镜像 + 触发重配置。magic 保护：不是 0xB007 的高 16 位就整条忽略。
    16'hb4: if(pwdata[31:16]==16'hB007) begin boot_cbsel<=pwdata[1:0]; boot_config<=pwdata[8]; end""",
    ),
    # 4) 读译码
    (
        """  16'hb0: prdata=perf_overlap; // sampling cycles overlapping DDR read/mix/write""",
        """  16'hb0: prdata=perf_overlap; // sampling cycles overlapping DDR read/mix/write
  16'hb4: prdata={22'b0,i_cfg_error_n,boot_config,6'b0,boot_cbsel}; // 应用中心：镜像号/触发/配置正常""",
    ),
    # 5) 能力位 + 6) 修订号
    (
        """  16'ha4: prdata=32'hf; // bit3 = doorbell queue (accept queue_go while busy)""",
        """  16'ha4: prdata=32'h1f; // bit3 = doorbell queue; bit4 = boot center (CBSEL/CONFIG)""",
    ),
    (
        """  16'hac: prdata=32'h26091503; // hardware build revision (+doorbell queue)""",
        """  16'hac: prdata=32'h26091504; // hardware build revision (+boot center CBSEL/CONFIG)""",
    ),
    # 7) 复位
    (
        """  perf_enable<=7; burst_cap<=32;""",
        """  perf_enable<=7; burst_cap<=32;
  boot_cbsel<=0; boot_config<=0;""",
    ),
]

# ------------------------------------------------------------ ddr3_example_top.v
TOP_EDITS = [
    (
        """   output                             system_spi_0_io_data_1_OE

   );""",
        """   output                             system_spi_0_io_data_1_OE,

   // 应用中心/多镜像：器件配置控制器（Remote Update）接口。
   // cfg_CBSEL = 要加载的 Flash 镜像号（0..3），cfg_CONFIG 拉高即触发器件
   // 自我重配置，cfg_ENA 恒 1，cfg_ERROR 是配置控制器的状态（低有效）。
   // 这四个名字必须与 riscv_hdmi.peri.xml 里 CONFIG_CTRL0 的绑定一致。
   output wire [1:0]                  cfg_CBSEL,
   output wire                        cfg_CONFIG,
   output wire                        cfg_ENA,
   input  wire                        cfg_ERROR

   );""",
    ),
    (
        """    .pwdata(apb_pwdata), .prdata(blit_prdata), .pready(), .pslverror(blit_error),""",
        """    .pwdata(apb_pwdata), .prdata(blit_prdata), .pready(), .pslverror(blit_error),
    // 应用中心：镜像选择/重配置触发（寄存器 0xb4）接到配置控制器
    .o_boot_cbsel(cfg_CBSEL), .o_boot_config(cfg_CONFIG), .i_cfg_error_n(cfg_ERROR),""",
    ),
]


def main():
    patch(os.path.join(ROOT, 'board', 'rtl', 'blit_dma_v2.v'), BLIT_EDITS, 'o_boot_cbsel')
    patch(os.path.join(ROOT, 'board', 'rtl', 'ddr3_example_top.v'), TOP_EDITS, 'cfg_CBSEL')

    # 根 rtl/ 只有引擎模块的副本（没有 ddr3_example_top.v），保持同步
    mirror = os.path.join(ROOT, 'rtl', 'blit_dma_v2.v')
    if os.path.exists(mirror):
        patch(mirror, BLIT_EDITS, 'o_boot_cbsel')

    # peri.xml: 打开 Remote Update，并把配置控制器时钟绑到 core_clk
    peri = os.path.join(ROOT, 'board', 'riscv_hdmi.peri.xml')
    text, crlf = load(peri)
    old = 'is_remote_update_enable="false" is_user_mode_enable="false"'
    if text.count(old) != 1:
        raise SystemExit('!! peri.xml: CONFIG_CTRL0 行不是期望的 1 处')
    new = 'is_remote_update_enable="true" is_user_mode_enable="false"'
    # 同时把该 ctrl 的时钟从空改成 core_clk（Remote Update 需要时钟）
    head, sep, tail = text.partition(old)
    ctrl_start = head.rfind('<efxpt:ctrl ')
    if ctrl_start < 0:
        raise SystemExit('!! peri.xml: 找不到 CONFIG_CTRL0 条目')
    ctrl = head[ctrl_start:] + new + tail[:tail.index('/>')]
    fixed = ctrl.replace('clock_name=""', 'clock_name="core_clk"')
    text = head[:ctrl_start] + fixed + tail[tail.index('/>'):]
    save(peri, text, crlf)
    print('patched board/riscv_hdmi.peri.xml (Remote Update ON, clock=core_clk)')

    print('OK: 记住还要给顶层加 cfg_ 端口对应的 pin/约束——这四个是配置控制器信号，不是封装引脚。')


if __name__ == '__main__':
    main()
