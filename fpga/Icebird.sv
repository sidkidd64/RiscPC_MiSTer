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
    "H0H8O[10:9],CPU,StrongARM 128M,ARM610 128M,ARM710 128M,StrongARM 256M;",
    "H0H8O[19:17],Boot :4,HD4-46,HD4-Plus,HD4,Editors,From SD;",
    "H0H8hASC0,HDF,Select :4;",
    "H0H8O[26],Writes :4,Temporary,Persistent;",
    "H0H8O[22:20],Data :5 (RO),Off,Demos,Pouet,HD5,RPC-JASDOOM,From SD;",
    "H0H8hBSC1,HDF,Select :5;",
    "H0H8O[24:23],Floppy :0 (RO),Empty,IceModes,From SD;",
    "H0H8hCSC2,ADFADLIMGDSK,Select :0;",
    "H0H8hEO[25],Load IceModes,Manual,At boot;",
    "H0H8O[27],MIDI,Off,FluidSynth;",
    "H0H8O[16],Diagnostics,Off,Profile;",
    "H0H8HF-,:4 changes lost on exit;",
    "H0H8hF-,:4 writes directly to HDF;",
    "h3-,Check ROM in games/RiscPC;",
    "h4-,Check :4 boot image;",
    "h5-,Check :5 data image;",
    "hD-,Check :0 floppy image;",
    "h6-,Start failed. See RiscPC.log;",
    "h7-,Start RiscPC_82 helper;",
    "h8-,Starting desktop...;",
    "h1H9T[15],Start desktop;",
    "h9-,Use Source Auto for desktop;",
    "-;",
    "O[5],Source,Auto,Test Only;",
    "O[6],USB input,On,Off;",
    "O[7],PCM sound,On,Muted;",
    "H1-,After RISC OS shutdown;",
    "H1T[8],Stop desktop;",
    "-;",
    "O[2:1],Pattern,Test Card,Colour Bars,Grid,Greyscale;",
    "O[4],Aspect ratio,4:3,Full Screen;",
    "-;",
    "v,0;",
    "V,v0.0.88 MIDI"
};

wire clk_sys;
wire [127:0] status;
wire live, indexed, vga, svga, vblank, timing_svga;
wire launch_ready, launching;
wire [2:0] launch_error;
// hN shows a row when mask bit N is set, HN hides it. Profiles are
// cold-boot choices. No model or image can be changed in a live session.
wire mode_disc = !status[26] && status[24:23] == 2'd1 && status[19:17] <= 3'd1 && status[10:9] == 2'd0;
wire [15:0] menu_mask = {
    status[26], mode_disc, launch_error == 5, status[24:23] == 2'd2, // F, E, D, C
    status[22:20] == 3'd5, status[19:17] == 3'd4,        // B, A
    status[5], launching && !live,                         // 9, 8
    !live && !launch_ready && !launching,                       // 7
    launch_error == 4, launch_error == 3,                       // 6, 5
    launch_error == 2, launch_error == 1,                       // 4, 3
    |status[10:9], launch_ready, live                           // 2, 1, 0
};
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

// MiSTer SC0/SC1 persist the selected paths. The HPS opens them with
// the same IDE policy as fixed images. Never issue FPGA disk transfers.
// Main consumes either GUI key + F12 for the OSD. Bare F12 is RISC OS input.
hps_io #(.CONF_STR(CONF_STR), .VDNUM(3), .F12KEYMOD(1)) hps_io (
    .clk_sys(clk_sys), .HPS_BUS(HPS_BUS), .EXT_BUS(), .gamma_bus(),
    .ps2_key(ps2_key), .ps2_mouse(ps2_mouse),
    .buttons(), .status(status), .status_menumask(menu_mask),
    .status_set(1'b0), .status_in(128'd0), .ioctl_wait(1'b0),
    .ioctl_upload_req(1'b0), .sd_rd(3'b000), .sd_wr(3'b000),
    .info_req(1'b0), .ps2_kbd_led_use(kbd_led_use), .ps2_kbd_led_status(kbd_leds),
    .new_vmode(timing_svga), .video_rotated(1'b0)
);

assign CLK_VIDEO = clk_sys;
assign VIDEO_ARX = status[4] ? 13'd0 : 13'd4;
assign VIDEO_ARY = status[4] ? 13'd0 : 13'd3;


// Synchronize the framework reset. The video raster never stops.
(* altera_attribute = "-name SYNCHRONIZER_IDENTIFICATION FORCED" *)
reg [1:0] reset_pipe = 2'b11;
always @(posedge clk_sys) reset_pipe <= {reset_pipe[0],RESET};

wire [18:0] pixel_addr;
wire [9:0] pixel_x;
wire [8:0] pixel_y;
wire [23:0] pixel;
assign LED_USER = live && indexed;
assign DDRAM_CLK = clk_sys;
assign DDRAM_BE = 8'hff;
icebird_link link (
    .clk(clk_sys), .reset(reset_pipe[1]), .vblank(vblank),
    .ps2_key(ps2_key), .ps2_mouse(ps2_mouse),
    .stop_desktop(status[8]),
    .start_desktop(status[15] && !status[5]),
    .profile({status[27],status[26],mode_disc && status[25],status[24:23],status[22],status[19],status[16],status[21:20],status[18:17],status[10:9]}),
    .launch_ready(launch_ready), .launch_error(launch_error), .launching(launching),
    .input_blocked(osd_pipe[1] | status[5] | status[6]),
    .kbd_leds(kbd_leds), .kbd_led_use(kbd_led_use),
    .pcm_left(pcm_left), .pcm_right(pcm_right),
    .pixel_x(pixel_x), .pixel_y(pixel_y),
    .pixel_addr(pixel_addr), .pixel(pixel), .live(live), .indexed(indexed), .vga(vga), .svga(svga),
    .addr(DDRAM_ADDR), .burst(DDRAM_BURSTCNT), .busy(DDRAM_BUSY),
    .rd(DDRAM_RD), .wr(DDRAM_WE), .wdata(DDRAM_DIN),
    .rdata(DDRAM_DOUT), .ready(DDRAM_DOUT_READY)
);

icebird_video video (
    .clk(clk_sys),
    .use_live(live && !status[5]), .indexed(indexed), .vga(vga), .svga(svga), .pixel(pixel),
    .pixel_x(pixel_x), .pixel_y(pixel_y),
    .pixel_addr(pixel_addr), .vblank(vblank),
    .pattern(status[2:1]), .ce(CE_PIXEL), .timing_svga(timing_svga),
    .rgb({VGA_R,VGA_G,VGA_B}), .hs(VGA_HS), .vs(VGA_VS), .de(VGA_DE)
);

endmodule
