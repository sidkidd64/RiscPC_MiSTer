// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_video;
    reg clk = 0, reset = 0, freeze = 0;
    reg [1:0] pattern = 0;
    wire [23:0] rgb;
    wire hs, vs, de;
    reg use_live = 0;
    reg osd_open = 0;
    reg indexed = 0;
    reg vga = 0;
    reg [23:0] pixel;
    wire [18:0] pixel_addr;
    reg [18:0] scan_addr;
    wire vblank;
    // Use all address bits in the mock RGB value to expose lost columns
    // or lines. Check the same address during blanking and under Test Only.
    always @(posedge clk) begin
        pixel <= {5'h19,pixel_addr};
        scan_addr <= pixel[18:0];
    end
    icebird_video dut (.clk(clk), .reset(reset), .pattern(pattern), .freeze(freeze),
                       .osd_open(osd_open),
                       .pixel_addr(pixel_addr), .vblank(vblank),
                       .use_live(use_live), .indexed(indexed), .vga(vga), .pixel(pixel),
                       .rgb(rgb), .hs(hs), .vs(vs), .de(de));
    always #19.841 clk = ~clk; // 25.2 MHz

    integer frame, y, x;
    reg [3:0] level;
    reg [18:0] expected_pixel;
    integer blanks = 0;

    task automatic check_rgb(input [23:0] expected);
        if (rgb !== expected)
            $fatal(1, "frame %0d (%0d,%0d) RGB=%h expected=%h", frame, x, y, rgb, expected);
    endtask

    initial begin
        // The ROM and the output register add two rising edges to (0,0).
        @(negedge clk);
        for (frame = 0; frame < 14; frame = frame + 1)
            for (y = 0; y < 525; y = y + 1)
                for (x = 0; x < 800; x = x + 1) begin
                    @(negedge clk);
                    if (de !== (x < 640 && y < 480) ||
                        hs !== (x >= 656 && x < 752) ||
                        vs !== (y >= 490 && y < 492))
                        $fatal(1, "frame %0d (%0d,%0d) DE/HS/VS=%b%b%b", frame, x, y, de, hs, vs);
                    if (^rgb === 1'bx)
                        $fatal(1, "undefined RGB frame %0d (%0d,%0d)", frame, x, y);
                    if (frame == 11 || frame == 12) begin
                        expected_pixel = de ? y*640 + x : 0;
                        if (scan_addr !== expected_pixel)
                            $fatal(1,"VGA (%0d,%0d) address %0d expected %0d",x,y,scan_addr,expected_pixel);
                    end

                    // Change the menu selection early. The current frame must
                    // finish intact. Reset across HS without losing the raster.
                    if (y == 123 && x == 207) begin
                        pattern = pattern + 2'd1;
                        freeze = ~freeze;
                        use_live = frame == 3 || frame == 5 || (frame >= 7 && frame != 10);
                        osd_open = frame == 7 || frame == 8;
                    end
                    if (vblank) begin
                        if (de || blanks != frame) $fatal(1,"bad blank pulse");
                        blanks = blanks + 1;
                        indexed = frame == 5 || frame >= 7;
                        vga = frame == 10 || frame == 11;
                    end
                    if (frame == 1 && y == 200) begin
                        if (x == 644) reset = 1;
                        if (x == 780) reset = 0;
                    end

                    if (!de) check_rgb(24'h000000);
                    else case (frame)
                        0: begin
                            if (x == 0 && y == 0) check_rgb(24'hffffff);
                            if (x == 10 && y == 10) check_rgb(24'h081226);
                            // Lower-case i and original Icebird ROM pixels,
                            // including an index beyond the 6-bit boundary.
                            if (x == 88 && y == 24) check_rgb(24'h081226);
                            if (x == 90 && y == 24) check_rgb(24'hd4faff);
                            // Upper-case M in MiSTer, then the two credit
                            // labels and signatures above the side marks.
                            if ((x == 170 || x == 178) && y == 24) check_rgb(24'hd4faff);
                            if ((x == 34 || x == 424) && y == 256) check_rgb(24'h43e8ff);
                            if ((x == 98 || x == 192 || x == 602) && y == 256)
                                check_rgb(24'hd4faff);
                            if (x == 546 && y == 270) check_rgb(24'hd4faff);
                            if ((x == 290 || x == 291) && (y == 132 || y == 133))
                                check_rgb(24'h9e8dba);
                            if (x == 328 && y == 144) check_rgb(24'h7f63a6);
                            if (x == 314 && y == 160) check_rgb(24'hffffff);
                            // RiscPC badge. Check the doubled pixel rows at
                            // the acorn's cup and both weights of lettering.
                            if (x == 186 || x == 187) begin
                                if (y == 328 || y == 329) check_rgb(24'h081226);
                                if (y == 330 || y == 331) check_rgb(24'h75ed20);
                            end
                            if (x == 232 && y == 327) check_rgb(24'hffffff);
                            if (x == 248 && y == 310) check_rgb(24'h081226);
                            if (x == 390 && y == 345) check_rgb(24'hffffff);
                            if (x >= 64 && x < 72 && y >= 410 && y < 416)
                                check_rgb(24'hff9c46);
                        end
                        1,5: case (x / 80)
                            0: check_rgb(24'hffffff);
                            1: check_rgb(24'hffff00);
                            2: check_rgb(24'h00ffff);
                            3: check_rgb(24'h00ff00);
                            4: check_rgb(24'hff00ff);
                            5: check_rgb(24'hff0000);
                            6: check_rgb(24'h0000ff);
                            7: check_rgb(24'h000000);
                        endcase
                        2: begin
                            if (x == 0 && y == 0) check_rgb(24'hffffff);
                            if (x == 101 && y == 101) check_rgb(24'h000000);
                            if (x == 120 && y == 101) check_rgb(24'h707883);
                            if (x == 101 && y == 360) check_rgb(24'h707883);
                            if ((x == 320 && y == 361) || (x == 101 && y == 240))
                                check_rgb(24'h43e8ff);
                        end
                        3,7,11: begin
                            level = x / 40;
                            check_rgb({6{level}});
                        end
                        4: begin
                            expected_pixel = (y/2)*320 + x/2;
                            check_rgb({5'h19,expected_pixel});
                        end
                        12: check_rgb({5'h19,expected_pixel});
                        6,8,9,10,13: begin
                            expected_pixel = (y*8/15)*640 + x;
                            // The ribbon opens and closes mid-frame but only
                            // takes effect at vertical blank. Check its first
                            // glyph moving left and every pixel after closing.
                            if ((frame == 8 || frame == 9) && x >= 32 && x < 608 &&
                                y >= 440 && y < 472) begin
                                if (y == 440 || y == 471) check_rgb(24'h2284c6);
                                if (y == 448 && x == 68)
                                    check_rgb(frame == 8 ? 24'h0e2040 : 24'hffffff);
                                if (y == 448 && x == 69) check_rgb(24'hffffff);
                                if (y == 448 && x == 197) check_rgb(24'hfff1c8);
                                if (y == 456 && x == 73) check_rgb(24'h43e8ff);
                                if (y == 456 && x == 196) check_rgb(24'hff9c46);
                            end else check_rgb({5'h19,expected_pixel});
                        end
                    endcase
                end
        if (blanks != 14) $fatal(1,"missing blank pulse");
        $display("PASS: 14 frames, sync, patterns, 320x240 2x, 640x256, 640x480 VGA, Test Only, fallback, OSD scroll and clean close");
        $finish;
    end
endmodule
