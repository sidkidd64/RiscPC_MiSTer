// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_video;
    reg clk = 0, reset = 0, freeze = 0;
    reg [1:0] pattern = 0;
    wire [23:0] rgb;
    wire hs, vs, de;
    reg use_live = 0;
    reg indexed = 0;
    reg [23:0] pixel;
    wire [17:0] pixel_addr;
    wire vblank;
    // Use all address bits in the mock RGB value to expose lost columns
    // or lines, including addresses past the legacy 17-bit range.
    always @(posedge clk) pixel <= {6'h29,pixel_addr};
    icebird_video dut (.clk(clk), .reset(reset), .pattern(pattern), .freeze(freeze),
                       .pixel_addr(pixel_addr), .vblank(vblank),
                       .use_live(use_live), .indexed(indexed), .pixel(pixel),
                       .rgb(rgb), .hs(hs), .vs(vs), .de(de));
    always #19.841 clk = ~clk; // 25.2 MHz

    integer frame, y, x;
    reg [3:0] level;
    reg [17:0] expected_pixel;
    integer blanks = 0;

    task automatic check_rgb(input [23:0] expected);
        if (rgb !== expected)
            $fatal(1, "frame %0d (%0d,%0d) RGB=%h expected=%h", frame, x, y, rgb, expected);
    endtask

    initial begin
        // The ROM and the output register add two rising edges to (0,0).
        @(negedge clk);
        for (frame = 0; frame < 8; frame = frame + 1)
            for (y = 0; y < 525; y = y + 1)
                for (x = 0; x < 800; x = x + 1) begin
                    @(negedge clk);
                    if (de !== (x < 640 && y < 480) ||
                        hs !== (x >= 656 && x < 752) ||
                        vs !== (y >= 490 && y < 492))
                        $fatal(1, "frame %0d (%0d,%0d) DE/HS/VS=%b%b%b", frame, x, y, de, hs, vs);
                    if (^rgb === 1'bx)
                        $fatal(1, "undefined RGB frame %0d (%0d,%0d)", frame, x, y);

                    // Change the menu selection early. The current frame must
                    // finish intact. Reset across HS without losing the raster.
                    if (y == 123 && x == 207) begin
                        pattern = pattern + 2'd1;
                        freeze = ~freeze;
                        use_live = frame == 3 || frame == 5;
                    end
                    if (vblank) begin
                        if (de || blanks != frame) $fatal(1,"bad blank pulse");
                        blanks = blanks + 1;
                        indexed = frame == 5;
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
                        3,7: begin
                            level = x / 40;
                            check_rgb({6{level}});
                        end
                        4: begin
                            expected_pixel = (y/2)*320 + x/2;
                            check_rgb({6'h29,expected_pixel});
                        end
                        6: begin
                            expected_pixel = (y*8/15)*640 + x;
                            check_rgb({6'h29,expected_pixel});
                        end
                    endcase
                end
        if (blanks != 8) $fatal(1,"missing blank pulse");
        $display("PASS: 8 frames, sync through reset, patterns, 320x240 2x, 640x256 all columns and fallback");
        $finish;
    end
endmodule
