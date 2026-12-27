// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_vga;
    reg clk = 0, reset = 1, vblank = 0;
    reg [10:0] ps2_key = 0;
    reg [24:0] ps2_mouse = 0;
    reg input_blocked = 0;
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
    wire busy = cycles[2:0] < 3;
    reg stop_desktop = 0;
    wire start_desktop = 0;
    wire [13:0] profile = 0;
    wire launch_ready, launching;
    wire [2:0] launch_error;
    icebird_link dut (.*);
    always #12.5 clk = ~clk;

    localparam NPIX = 640*480, LEN = NPIX + 256*4;
    localparam [31:0] EVEN = 32'h34100000, ODD = 32'h34180000;
    reg [7:0] screen [0:LEN-1];
    integer fd;
    initial begin
        fd = $fopen("frame.vga","rb");
        if (!fd || $fread(screen,fd) != LEN) $fatal(1,"bad 8bpp HPS frame");
        $fclose(fd);
    end

    // Bank 0 is the QEMU fixture. Bank 1 exercises all 256 entries and
    // distinguishes byte lanes, high address bits and RGB channel order.
    function automatic [7:0] sample(input odd, input integer n);
        reg [7:0] index;
        begin
            index = n[9:2];
            if (!odd) sample = screen[n];
            else if (n < NPIX) sample = n[7:0] ^ n[15:8] ^ {5'b0,n[18:16]};
            else case (n[1:0])
                0: sample = index;
                1: sample = index ^ 8'h5a;
                2: sample = ~index;
                3: sample = 0;
            endcase
        end
    endfunction

    // Model one outstanding DDR burst, with independent stalls on the
    // request and read-data paths. Use the actual bus address for bank
    // selection even while the HPS is announcing the next picture.
    reg [31:0] header = 32'h44000019;
    reg [23:0] ack = 0;
    wire [31:0] pa = {addr,3'b000};
    wire [102:0] request = {rd,wr,addr,burst,wr ? wdata : 64'd0};
    reg [102:0] held;
    reg stalled = 0, fetching_header = 0, slot = 0;
    integer left = 0, offset = 0, k;
    always @(posedge clk) begin
        cycles <= cycles + 1;
        if (cycles > 1000000) $fatal(1,"VGA timeout");
        if (stalled && request !== held) $fatal(1,"VGA request changed during BUSY");
        stalled <= (rd || wr) && busy && !reset;
        held <= request;
        if (!reset && (rd || wr) && !busy) begin
            if (left != 0 || (rd && wr)) $fatal(1,"overlapping VGA requests");
            if (wr) begin
                if (burst !== 1) $fatal(1,"unexpected write burst");
                if (pa == 32'h34000000) begin
                    if (wdata[63:32] !== 32'h52504346) $fatal(1,"wrong VGA signature");
                    ack <= wdata[23:0];
                end else if (pa == 32'h34000008) begin
                    if ({wdata[63:32],wdata[23:0]} !== {32'h5250434d,24'h00c000})
                        $fatal(1,"wrong profile beacon during VGA");
                end else if (pa !== 32'h34000080) $fatal(1,"unexpected write %h",pa);
            end else begin
                left <= burst;
                fetching_header <= pa == 32'h34000040;
                if (pa == 32'h34000040) begin
                    if (burst !== 1) $fatal(1,"VGA header burst");
                end else begin
                    if (burst !== 32 || pa[7:0] !== 0 ||
                        !((pa >= EVEN && pa <= EVEN+LEN-256) ||
                          (pa >= ODD && pa <= ODD+LEN-256)))
                        $fatal(1,"VGA DMA address %h burst %d",pa,burst);
                    slot <= pa >= ODD;
                    offset <= pa - (pa >= ODD ? ODD : EVEN);
                end
            end
        end
        ready <= 0;
        if (left != 0 && cycles % 5 != 0) begin
            ready <= 1;
            left <= left - 1;
            if (fetching_header) rdata <= {32'hdeadbeef,header};
            else begin
                for (k=0; k<8; k=k+1) rdata[8*k +: 8] <= sample(slot,offset+k);
                offset <= offset + 8;
            end
        end
    end

    task automatic raster(input odd);
        integer x,y,i,p;
        reg [7:0] idx;
        reg [23:0] expected;
        begin
            vblank = 1;
            @(negedge clk);
            vblank = 0;
            repeat (35999) @(negedge clk);
            if (ack !== (odd ? 24'h21 : 24'h20)) $fatal(1,"VGA ACK %h",ack);
            for (y=0; y<480; y=y+1) begin
                if (!odd && y == 240) header = 32'h44000021;
                for (x=0; x<640; x=x+1) begin
                    i = 640*y + x;
                    pixel_addr = i;
                    @(negedge clk);
                    if (odd) begin
                        idx = i ^ (i >> 8) ^ (i >> 16);
                        expected = {~idx,idx ^ 8'h5a,idx};
                    end else begin
                        p = NPIX + 4*screen[i];
                        expected = {screen[p+2],screen[p+1],screen[p]};
                    end
                    if (live !== 1 || indexed !== 1 || vga !== 1 || pixel !== expected)
                        $fatal(1,"VGA bank %d (%d,%d) RGB %h expected %h",odd,x,y,pixel,expected);
                end
                pixel_addr = 0;
                repeat (160) @(negedge clk);
            end
        end
    endtask

    initial begin
        repeat (8) @(negedge clk);
        reset = 0;
        repeat (45000) @(negedge clk);
        header = 32'h44000020;
        repeat (45000) @(negedge clk);
        if (live !== 0) $fatal(1,"VGA before vblank");
        raster(0);
        raster(1);
        $display("PASS: VGA 640x480, all 614400 pixels, DDR stalls, 256 colours and mid-scan publication");
        $finish;
    end
endmodule
