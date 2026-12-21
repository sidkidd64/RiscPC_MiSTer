// SPDX-License-Identifier: GPL-2.0-or-later
// Adapted for Icebird from MiSTer-devel/Template_MiSTer, Template.sv.
//============================================================================
//
//  This program is free software; you can redistribute it and/or modify it
//  under the terms of the GNU General Public License as published by the Free
//  Software Foundation; either version 2 of the License, or (at your option)
//  any later version.
//
//  This program is distributed in the hope that it will be useful, but WITHOUT
//  ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
//  more details.
//
//  You should have received a copy of the GNU General Public License along
//  with this program; if not, write to the Free Software Foundation, Inc.,
//  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
//
//============================================================================

module emu
(
	`include "sys/emu_ports.vh"
);

///////// Default values for ports not used in this core /////////

assign ADC_BUS  = 'Z;
assign USER_OUT = '1;
assign {UART_RTS, UART_TXD, UART_DTR} = 0;
assign {SD_SCK, SD_MOSI, SD_CS} = 'Z;
assign {SDRAM_DQ, SDRAM_A, SDRAM_BA, SDRAM_CLK, SDRAM_CKE, SDRAM_DQML, SDRAM_DQMH, SDRAM_nWE, SDRAM_nCAS, SDRAM_nRAS, SDRAM_nCS} = 'Z;

assign VGA_SL = 0;
assign VGA_F1 = 0;
assign VGA_SCALER  = 0;
assign VGA_DISABLE = 0;
assign HDMI_FREEZE = 0;
assign HDMI_BLACKOUT = 0;
assign HDMI_BOB_DEINT = 0;

assign AUDIO_S = 1'b1;
assign AUDIO_MIX = 0;

assign LED_DISK = 0;
assign LED_POWER = 0;
assign BUTTONS = 0;

//////////////////////////////////////////////////////////////////

localparam CONF_STR = {
    "RiscPC;;",
    "-,StrongARM SA-110;",
    "O[5],Source,Auto,Test Only;",
    "O[6],USB input,On,Off;",
    "O[7],Sound,On,Muted;",
    "-,After RISC OS shutdown;",
    "T[8],Stop desktop;",
    "-;",
    "O[2:1],Pattern,Test Card,Colour Bars,Grid,Greyscale;",
    "O[3],Sweep,Run,Pause;",
    "O[4],Aspect ratio,4:3,Full Screen;",
    "-;",
    "T[0],Restart Sweep;",
    "v,0;",
    "V,v0.0.50"
};

wire clk_sys;
wire [127:0] status;
wire [1:0] buttons;
wire [10:0] ps2_key;
wire [24:0] ps2_mouse;
wire [2:0] kbd_leds, kbd_led_use;
wire [15:0] pcm_left, pcm_right;
assign AUDIO_L = (status[5] || status[7]) ? 16'd0 : pcm_left;
assign AUDIO_R = (status[5] || status[7]) ? 16'd0 : pcm_right;
(* altera_attribute = "-name SYNCHRONIZER_IDENTIFICATION FORCED" *)
reg [1:0] osd_pipe = 2'b11;
always @(posedge clk_sys) osd_pipe <= {osd_pipe[0],OSD_STATUS};

// This instance name matches the PLL clock group in sys/sys_top.sdc.
pll pll (
    .refclk(CLK_50M), .rst(1'b0), .outclk_0(clk_sys), .locked()
);

hps_io #(.CONF_STR(CONF_STR)) hps_io (
    .clk_sys(clk_sys), .HPS_BUS(HPS_BUS), .EXT_BUS(), .gamma_bus(),
    .ps2_key(ps2_key), .ps2_mouse(ps2_mouse),
    .buttons(buttons), .status(status), .status_menumask(16'd0),
    .status_set(1'b0), .status_in(128'd0), .ioctl_wait(1'b0),
    .ioctl_upload_req(1'b0), .sd_rd(1'b0), .sd_wr(1'b0),
    .info_req(1'b0), .ps2_kbd_led_use(kbd_led_use), .ps2_kbd_led_status(kbd_leds),
    .new_vmode(1'b0), .video_rotated(1'b0)
);

assign CLK_VIDEO = clk_sys;
assign CE_PIXEL = 1'b1;
assign VIDEO_ARX = status[4] ? 13'd0 : 13'd4;
assign VIDEO_ARY = status[4] ? 13'd0 : 13'd3;


// Synchronize the framework reset. The video raster never stops.
(* altera_attribute = "-name SYNCHRONIZER_IDENTIFICATION FORCED" *)
reg [1:0] reset_pipe = 2'b11;
always @(posedge clk_sys) reset_pipe <= {reset_pipe[0],RESET};

wire [18:0] pixel_addr;
wire [23:0] pixel;
wire live, indexed, vga, vblank;
assign LED_USER = live && indexed;
assign DDRAM_CLK = clk_sys;
assign DDRAM_BE = 8'hff;
icebird_link link (
    .clk(clk_sys), .reset(reset_pipe[1]), .vblank(vblank),
    .ps2_key(ps2_key), .ps2_mouse(ps2_mouse),
    .stop_desktop(status[8]),
    .input_blocked(osd_pipe[1] | status[5] | status[6]),
    .kbd_leds(kbd_leds), .kbd_led_use(kbd_led_use),
    .pcm_left(pcm_left), .pcm_right(pcm_right),
    .pixel_addr(pixel_addr), .pixel(pixel), .live(live), .indexed(indexed), .vga(vga),
    .addr(DDRAM_ADDR), .burst(DDRAM_BURSTCNT), .busy(DDRAM_BUSY),
    .rd(DDRAM_RD), .wr(DDRAM_WE), .wdata(DDRAM_DIN),
    .rdata(DDRAM_DOUT), .ready(DDRAM_DOUT_READY)
);

icebird_video video (
    .clk(clk_sys), .reset(reset_pipe[1] | status[0] | buttons[1]),
    .use_live(live && !status[5]), .indexed(indexed), .vga(vga), .pixel(pixel),
    .pixel_addr(pixel_addr), .vblank(vblank),
    .osd_open(osd_pipe[1]), .pattern(status[2:1]), .freeze(status[3]),
    .rgb({VGA_R,VGA_G,VGA_B}), .hs(VGA_HS), .vs(VGA_VS), .de(VGA_DE)
);

endmodule
