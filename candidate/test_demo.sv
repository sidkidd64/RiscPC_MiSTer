// SPDX-License-Identifier: GPL-3.0-or-later
// Extend test_audio's stalled DDR model and continuous sample-by-sample
// comparison. Drive the same ticket sequence as the demo launcher while
// PCM is running. Leave the existing static VGA test unchanged.
`timescale 1ns/1ps
module test_demo;
    test_audio t();

    task automatic flip(input [31:0] ticket, input expected_vga);
        begin
            // Leave time for the complete DMA burst and the header check.
            repeat (80000) @(negedge t.clk);
            if (!t.dut.frame_pending || t.dut.last_header !== ticket)
                $fatal(1,"demo ticket not pending %h",ticket);
            t.vblank = 1;
            @(negedge t.clk);
            t.vblank = 0;
            if (t.dut.ack !== ticket[23:0] || !t.live || !t.indexed ||
                t.vga !== expected_vga || !t.dut.pcm_running)
                $fatal(1,"lost video or PCM during switch %h",ticket);
        end
    endtask

    initial begin
        wait(t.dut.pcm_running === 1'b1);
        // The base bench has already published the second VGA bank.
        flip(32'h44000003,1);
        t.header = 32'h42000004;
        flip(32'h42000004,0);
        t.header = 32'h42000005;
        flip(32'h42000005,0);
        t.header = 32'h44000006;
        flip(32'h44000006,1);
        wait(t.i == 1279);
        @(negedge t.clk);
        $display("PASS: VGA to packed demo banks and back, 1280 uninterrupted stereo frames, stalled DDR");
    end
endmodule
