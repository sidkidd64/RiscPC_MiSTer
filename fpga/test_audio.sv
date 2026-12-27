// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_audio;
    reg clk = 0, reset = 1, vblank = 0, input_blocked = 0;
    reg [10:0] ps2_key = 0;
    reg [24:0] ps2_mouse = 0;
    reg [18:0] pixel_addr = 0;
    wire [9:0] pixel_x = 0;
    wire [8:0] pixel_y = 0;
    wire [23:0] pixel;
    wire [15:0] pcm_left, pcm_right;
    wire [2:0] kbd_leds, kbd_led_use;
    wire live, indexed, vga, svga, rd, wr;
    wire [28:0] addr;
    wire [7:0] burst;
    wire [63:0] wdata;
    reg [63:0] rdata = 0;
    reg ready = 0;
    integer cycles = 0;
    wire busy = cycles[2:0] <= 3;
    reg stop_desktop = 0;
    wire start_desktop = 0;
    wire [13:0] profile = 0;
    wire launch_ready, launching;
    wire [2:0] launch_error;
    icebird_link dut (.*);
    always #12.5 clk = ~clk;

    reg [31:0] header = 32'h44000001;
    reg [15:0] head = 16'hfff8;
    reg [4:0] session = 5'd3;
    reg [2:0] leds = 3'b011;
    reg [7:0] tag = 8'ha5;
    wire [31:0] pa = {addr,3'b000};
    wire [102:0] request = {rd,wr,addr,burst,wr ? wdata : 64'd0};
    reg [102:0] held;
    reg stalled = 0, in_header, in_pcm;
    integer left = 0, offset = 0, blocks = 0;

    function automatic [31:0] stereo(input integer index);
        reg [15:0] l, r;
        begin
            l = 16'h8000 + 2*index;
            r = 16'h7fff - 2*index;
            stereo = {l,r};
        end
    endfunction

    always @(posedge clk) begin
        cycles <= cycles + 1;
        if (cycles > 1600000) $fatal(1,"audio timeout");
        if (stalled && request !== held) $fatal(1,"audio request changed during BUSY");
        stalled <= (rd || wr) && busy && !reset;
        held <= request;
        if (!reset && (rd || wr) && !busy) begin
            if (left != 0 || (rd && wr)) $fatal(1,"overlap");
            if (launch_ready || launching || launch_error) $fatal(1,"PCM armed launcher");
            if (wr && pa == 32'h34000008 &&
                {wdata[63:32],wdata[23:0]} !== {32'h5250434d,24'h00c000})
                $fatal(1,"wrong profile beacon during audio");
            if (rd) begin
                in_header <= pa == 32'h34000040;
                in_pcm <= pa[31:14] == (32'h34010000 >> 14);
                left <= burst;
                if (pa[31:14] == (32'h34010000 >> 14)) begin
                    if (burst !== 32 || pa !== 32'h34010000 + (((56+blocks)&63)*256))
                        $fatal(1,"wrong PCM ring address %h for block %d",pa,blocks);
                    offset <= blocks * 64;
                    blocks <= blocks + 1;
                end
            end
        end
        ready <= 0;
        if (left && cycles % 5 != 0) begin
            ready <= 1;
            left <= left - 1;
            if (in_header) rdata <= {tag,leds,session,head,header};
            else if (in_pcm) begin
                rdata <= {stereo(offset+1),stereo(offset)};
                offset <= offset+2;
            end else rdata <= 0;
        end
    end

    integer i;
    reg [31:0] expected;
    initial begin
        repeat (8) @(negedge clk);
        reset = 0;
        repeat (25000) @(negedge clk);
        if (kbd_led_use || blocks || pcm_left || pcm_right) $fatal(1,"retained state");
        header = 32'h44000002;
        repeat (40000) @(negedge clk);
        vblank = 1;
        @(negedge clk);
        vblank = 0;
        repeat (40000) @(negedge clk);
        if (!live || !vga || blocks || kbd_led_use !== 7 || kbd_leds !== leds)
            $fatal(1,"wrong LED state or stale audio");
        input_blocked = 1;
        repeat (16) @(negedge clk);
        if (kbd_led_use !== 0) $fatal(1,"OSD held LEDs");
        input_blocked = 0;
        leds = 3'b100;
        // A video publication now waits indefinitely for vblank.
        // PCM and LED traffic must continue independently.
        header = 32'h44000003;
        repeat (24000) @(negedge clk);
        head = 16'h000c;
        while (!pcm_left && !pcm_right) @(negedge clk);
        if (kbd_leds !== leds || kbd_led_use !== 7) $fatal(1,"LED update");
        for (i=0; i<1280; i=i+1) begin
            expected = stereo(i);
            if (pcm_left !== {expected[31],expected[31:17]} ||
                pcm_right !== {expected[15],expected[15:1]})
                $fatal(1,"wrong sample %d %h %h",i,pcm_left,pcm_right);
            // Derive the sample boundary from reset and the independent
            // cycle count. Expect exactly three advances in 2500 clocks.
            if (((cycles-8)*3)%2500 >= 3) $fatal(1,"PCM clock drift at %0d",i);
            repeat (832) @(negedge clk);
            if (pcm_left !== {expected[31],expected[31:17]} ||
                pcm_right !== {expected[15],expected[15:1]})
                $fatal(1,"short sample %0d",i);
            @(negedge clk);
            if (((cycles-8)*3)%2500 >= 3) @(negedge clk);
        end
        if (blocks != 20 || pcm_left !== 0 || pcm_right !== 0) $fatal(1,"underrun");
        head = 16'h0040; // Beyond the guard band. Discard rather than replay.
        repeat (24000) @(negedge clk);
        session = 5'd4;
        head = 16'h0048;
        repeat (24000) @(negedge clk);
        tag = 0;
        repeat (24000) @(negedge clk);
        if (blocks != 20 || kbd_led_use !== 0 || pcm_left || pcm_right) $fatal(1,"restart");
        $display("PASS: stereo signed PCM at 48 kHz, stalled DDR, ring wrap, video independence, underrun and lock LEDs");
        $finish;
    end
endmodule
