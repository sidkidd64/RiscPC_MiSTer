// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_video;
    reg clk = 0, reset = 0, freeze = 0;
    reg [1:0] pattern = 0;
    wire [23:0] rgb;
    wire hs, vs, de;
    icebird_video dut (.clk(clk), .reset(reset), .pattern(pattern), .freeze(freeze),
                       .rgb(rgb), .hs(hs), .vs(vs), .de(de));
    always #19.841 clk = ~clk; // 25.2 MHz

    integer frame, y, x;
    reg [3:0] level;

    task automatic check_rgb(input [23:0] expected);
        if (rgb !== expected)
            $fatal(1, "frame %0d (%0d,%0d) RGB=%h expected=%h", frame, x, y, rgb, expected);
    endtask

    initial begin
        // The ROM and the output register add two rising edges to (0,0).
        @(negedge clk);
        for (frame = 0; frame < 4; frame = frame + 1)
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
                        1: case (x / 80)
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
                        3: begin
                            level = x / 40;
                            check_rgb({6{level}});
                        end
                    endcase
                end
        $display("PASS: 4 frames, 640x480 active, 800x525 total, sync through reset, black blanking and frame-latched patterns");
        $finish;
    end
endmodule
