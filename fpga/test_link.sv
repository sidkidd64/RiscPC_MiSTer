// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_link;
    reg clk = 0, reset = 1, vblank = 0;
    reg [16:0] pixel_addr = 0;
    wire [15:0] pixel;
    wire live, rd, wr;
    wire [28:0] addr;
    wire [7:0] burst;
    wire [63:0] wdata;
    reg [63:0] rdata = 0;
    reg ready = 0;
    integer cycles = 0;
    wire busy = cycles[2:0] < 3;
    icebird_link dut (.*);
    always #19.841 clk = ~clk;

    // Model retained DDR contents at startup and two distinct RGB565 buffers.
    reg [31:0] header = 32'h41000019;
    // Load the real QEMU sender frame as bytes, least significant byte first.
    reg [7:0] picture [0:153599];
    integer fd;
    initial begin
        fd = $fopen("frame.rgb565","rb");
        if (!fd || $fread(picture,fd) != 153600) $fatal(1,"bad sender frame");
        $fclose(fd);
    end
    function automatic [15:0] sample(input odd, input integer n);
        sample = odd ? (n[15:0] ^ {16{n[16]}} ^ 16'hc1fb) :
                       {picture[2*n+1],picture[2*n]};
    endfunction

    wire [31:0] pa = {addr,3'b000};
    wire [31:0] base = header[0] ? 32'h34080000 : 32'h34040000;
    integer left = 0, offset = 0, words = 0, heartbeats = 0;
    reg fetching_header, slot;
    reg [7:0] tick;
    reg [23:0] ack;
    reg stalled = 0;
    wire [102:0] request = {rd,wr,addr,burst,wr ? wdata : 64'd0};
    reg [102:0] held;
    always @(posedge clk) begin
        cycles <= cycles + 1;
        if (cycles > 2000000) $fatal(1,"link timeout");
        if (stalled && request !== held) $fatal(1,"request changed during BUSY");
        stalled <= (rd || wr) && busy && !reset;
        held <= request;
        if (!reset && (rd || wr) && !busy) begin
            if (left != 0 || (rd && wr)) $fatal(1,"overlapping requests");
            if (wr) begin
                if (pa !== 32'h34000000 || burst !== 1 || wdata[63:32] !== 32'h49423431)
                    $fatal(1,"unexpected DDR write %h %h",pa,wdata);
                if (heartbeats && tick === wdata[31:24]) $fatal(1,"stale heartbeat");
                tick <= wdata[31:24];
                ack <= wdata[23:0];
                heartbeats <= heartbeats + 1;
            end else begin
                fetching_header <= pa == 32'h34000040;
                left <= burst;
                if (pa == 32'h34000040) begin
                    if (burst !== 1) $fatal(1,"header burst");
                end else begin
                    if (burst !== 32 || pa !== base + (words % 19200)*8)
                        $fatal(1,"payload address %h burst %d word %d",pa,burst,words);
                    words <= words + burst;
                    offset <= (words % 19200)*4;
                    slot <= pa[19];
                end
            end
        end
        // Data beats can arrive during BUSY, with gaps unrelated to BUSY.
        ready <= 0;
        if (left > 0 && cycles % 5 != 0) begin
            ready <= 1;
            left <= left - 1;
            rdata <= fetching_header ? {32'hdeadbeef,header} :
                {sample(slot,offset+3),sample(slot,offset+2),
                 sample(slot,offset+1),sample(slot,offset)};
            offset <= offset + 4;
        end
    end

    task automatic blank;
        integer old;
        begin
            old = heartbeats;
            vblank = 1;
            @(negedge clk);
            vblank = 0;
            while (heartbeats == old) @(negedge clk);
            repeat (16) @(negedge clk);
        end
    endtask

    task automatic scan(input odd);
        integer i;
        for (i = 0; i < 76800; i = i+1) begin
            pixel_addr = i;
            @(negedge clk);
            if (live !== 1 || pixel !== sample(odd,i))
                $fatal(1,"front changed or bad RGB565 at %d got %h",i,pixel);
        end
    endtask

    initial begin
        repeat (8) @(negedge clk);
        reset = 0;
        repeat (60000) @(negedge clk);
        blank();
        if (live !== 0 || words != 0) $fatal(1,"replayed stale startup frame");
        header = 32'h4100001a;
        repeat (90000) @(negedge clk);
        if (live !== 0 || words != 19200) $fatal(1,"early or missing first frame");
        blank();
        if (ack !== 24'h1a) $fatal(1,"first ACK %h",ack);
        header = 32'h4100001b;
        scan(0); // Check the whole front while the next frame is arriving.
        if (words != 38400) $fatal(1,"missing second frame");
        blank();
        if (ack !== 24'h1b) $fatal(1,"second ACK %h",ack);
        scan(1);
        header = 32'h4100001c;
        while (words < 40000) @(negedge clk);
        header = 32'h4100001e; // Replace the publication during DMA.
        while (words < 57600) @(negedge clk);
        header = 0; // No replacement frame to accept.
        repeat (30000) @(negedge clk);
        blank();
        if (ack !== 24'h1b) $fatal(1,"ACKed inconsistent frame %h",ack);
        scan(1);
        repeat (40) blank();
        if (live !== 0) $fatal(1,"no fallback on sender timeout");
        $display("PASS: DDR stalls, stale startup, HPS frame, RGB565, vblank flips, ACK, header race and timeout");
        $finish;
    end
endmodule
