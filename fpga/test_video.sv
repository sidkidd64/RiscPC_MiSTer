// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_video;
    reg clk = 0;
    reg [1:0] pattern = 0;
    wire [23:0] rgb;
    wire hs, vs, de;
    reg use_live = 0;
    reg indexed = 0;
    reg vga = 0;
    reg [23:0] pixel;
    wire [18:0] pixel_addr;
    reg [18:0] scan_addr;
    wire vblank, ce, timing_svga;
    // Use all address bits in the mock RGB value to expose lost columns
    // or lines. Check the same address during blanking and under Test Only.
    always @(posedge clk) begin
        pixel <= {5'h19,pixel_addr};
        scan_addr <= pixel[18:0];
    end
    icebird_video dut (.clk(clk), .pattern(pattern), .svga(1'b0), .ce(ce), .timing_svga(timing_svga),
                       .pixel_addr(pixel_addr), .vblank(vblank),
                       .use_live(use_live), .indexed(indexed), .vga(vga), .pixel(pixel),
                       .rgb(rgb), .hs(hs), .vs(vs), .de(de));
    always #12.5 clk = ~clk; // 40 MHz

    integer frame, y, x;
    reg [3:0] level;
    reg [18:0] expected_pixel;
    integer blanks = 0;
    reg [23:0] first_card [0:307199];

    task automatic check_rgb(input [23:0] expected);
        if (rgb !== expected)
            $fatal(1, "frame %0d (%0d,%0d) RGB=%h expected=%h", frame, x, y, rgb, expected);
    endtask

    // vblank is a one-cycle request even when the previous pixel was held.
    always @(negedge clk) if (vblank) begin
        if (de || blanks != frame) $fatal(1,"bad blank pulse");
        blanks = blanks + 1;
        indexed = frame == 5 || frame >= 7;
        vga = frame == 10 || frame == 11;
    end
    initial begin
        // The ROM and the output register add two rising edges to (0,0).
        @(negedge clk);
        for (frame = 0; frame < 16; frame = frame + 1)
            for (y = 0; y < 525; y = y + 1)
                for (x = 0; x < 800; x = x + 1) begin
                    do @(negedge clk); while (ce !== 1);
                    if (timing_svga !== 0) $fatal(1,"wrong timing");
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
                    // finish intact. Return to the card for two full frames.
                    if (y == 123 && x == 207) begin
                        pattern = frame >= 13 ? 2'd0 : pattern + 2'd1;
                        use_live = frame == 3 || frame == 5 ||
                                   (frame >= 7 && frame != 10 && frame < 13);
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
                            // The left stem of R must stay vertical in
                            // ARM610, ARM710 and StrongARM across all nine rows.
                            if (y >= 410 && y < 428) begin
                                if (x == 96 || x == 288 || x == 552) check_rgb(24'hffffff);
                                if (x == 95 || x == 287 || x == 551) check_rgb(24'h081226);
                            end
                            // Pin one on the three offset CPU packages.
                            if (y == 370 && (x == 122 || x == 324 || x == 482))
                                check_rgb(24'hf1f5da);
                            // The gold contacts start after the left shoulder.
                            if (y == 396 && (x == 82 || x == 274 || x == 466))
                                check_rgb(24'hffda6d);
                            if (x >= 64 && x < 576 && y >= 404 && y < 410)
                                check_rgb(24'h081226);
                            first_card[y*640+x] = rgb;
                        end
                        14,15: check_rgb(first_card[y*640+x]);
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
                            check_rgb({5'h19,expected_pixel});
                        end
                    endcase
                end
        if (blanks != 16) $fatal(1,"missing blank pulse");
        $display("PASS: 16 frames, sync, patterns, 320x240 2x, 640x256, 640x480 VGA, Test Only, static processor card and clean fallback");
        $finish;
    end
endmodule
