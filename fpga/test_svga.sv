// SPDX-License-Identifier: GPL-3.0-or-later
// Full link and output pipeline. Drive fresh tickets mid-raster and check
// every RGB lane, sync and CE in both modes, including the final DDR burst.
`timescale 1ns/1ps
module test_svga;
    reg clk = 0, reset = 1;
    always #12.5 clk = ~clk;
    wire [10:0] ps2_key = 0;
    wire [24:0] ps2_mouse = 0;
    wire input_blocked = 0, start_desktop = 0, stop_desktop = 0;
    wire [5:0] profile = 6'h25;
    wire launch_ready, launching;
    wire [2:0] launch_error, kbd_leds, kbd_led_use;
    wire [15:0] pcm_left, pcm_right;
    wire [18:0] pixel_addr;
    wire [23:0] pixel, rgb;
    wire vblank, live, indexed, vga, svga, timing_svga, ce, hs, vs, de;
    wire [28:0] addr;
    wire [7:0] burst;
    wire rd, wr;
    wire [63:0] wdata;
    reg [63:0] rdata = 0;
    reg ready = 0;
    integer cycles = 0;
    wire busy = cycles[2:0] < 3;
    icebird_link link (.*);
    icebird_video scan (.pattern(2'b00), .use_live(live), .*);

    localparam [31:0] EVEN = 32'h34100000, ODD = 32'h34180000,
                      RGB0 = 32'h34200000, RGB1 = 32'h34400000;
    reg [31:0] header = 32'h53000001;
    reg [23:0] ack = 0;
    integer blanks = 0, profiles = 0;
    wire [31:0] pa = {addr,3'b000};
    wire [102:0] req = {rd,wr,addr,burst,wr ? wdata : 64'd0};
    reg [102:0] held;
    reg stalled = 0, from_header = 0, from_pcm = 0, from_rgb = 0, slot = 0;
    integer left = 0, offset = 0, limit = 0, k;
    // The mapping depends on the bank, the row address and every byte
    // lane. Palette contents differ in all three colour channels.
    function automatic [7:0] pen(input bank,input integer i);
        pen = i[7:0] ^ i[15:8] ^ {i[18:16],5'h13} ^ (bank ? 8'hd1 : 8'h27);
    endfunction
    function automatic [23:0] colour(input bank,input [7:0] p);
        colour = bank ? {p,p ^ 8'hf2,~p} : {~p,p ^ 8'h49,p};
    endfunction
    function automatic [23:0] direct(input integer i);
        direct = {i[18:11] ^ 8'h97,i[12:5] ^ 8'ha3,i[7:0] ^ 8'h5d};
    endfunction

    // +fixture tests the HPS byte stream against the same pixel oracle.
    reg [7:0] rgb640 [0:1228799], rgb800 [0:1919999];
    integer fd, count;
    reg fixture = 0;
    initial if ($test$plusargs("fixture")) begin
        fixture = 1;
        fd = $fopen("frame.640","rb");
        if (!fd) $fatal(1,"missing frame.640");
        count = $fread(rgb640,fd);
        if (count != 1228800 || $fgetc(fd) != -1) $fatal(1,"bad frame.640 size");
        $fclose(fd);
        fd = $fopen("frame.800","rb");
        if (!fd) $fatal(1,"missing frame.800");
        count = $fread(rgb800,fd);
        if (count != 1920000 || $fgetc(fd) != -1) $fatal(1,"bad frame.800 size");
        $fclose(fd);
    end

    // Deliver 24 PCM blocks across two truecolour scans with DDR stalls.
    reg [15:0] head = 0;
    integer blocks = 0, samples = 0;
    function automatic [31:0] stereo(input integer i);
        stereo = {i[14:0],1'b0,~i[14:0],1'b0};
    endfunction
    always @(negedge clk) if (!reset && ((cycles-8)*3)%2500 < 3) begin
        if (pcm_right || pcm_left || (samples > 0 && samples < 1536)) begin
            if (samples >= 1536 || pcm_left !== samples[15:0] || pcm_right !== ~samples[15:0])
                $fatal(1,"PCM discontinuity at %0d",samples);
            samples = samples + 1;
        end
    end

    wire [7:0] palette_ix = (offset-limit) >> 2;
    wire [31:0] native_base = pa >= RGB1 ? RGB1 : RGB0;
    wire [31:0] native_len = pa < RGB1 && ack == 6 ? 1228800 : 1920000;
    wire [31:0] indexed_len = pa < ODD && ack <= 4 && header[7:0] >= 4 ? 307200 : 480000;
    always @(posedge clk) begin
        cycles <= cycles + 1;
        if (cycles > 5500000) $fatal(1,"SVGA timeout");
        if (vblank) blanks <= blanks+1;
        if (stalled && req !== held) $fatal(1,"BUSY altered request");
        held <= req;
        stalled <= !reset && (rd || wr) && busy;
        if (!reset && (rd || wr) && !busy) begin
            if ((rd && wr) || left) $fatal(1,"DDR overlap");
            if (wr) begin
                if (burst !== 1) $fatal(1,"unexpected write burst");
                if (pa == 32'h34000000) begin
                    if (wdata[63:32] !== 32'h52504346 || wdata[31:24] !== blanks[7:0])
                        $fatal(1,"heartbeat");
                    ack <= wdata[23:0];
                end else if (pa == 32'h34000008) begin
                    if (wdata !== {32'h52504350,blanks[7:0],24'h00e500})
                        $fatal(1,"profile and capability");
                    profiles <= profiles+1;
                end else if (pa !== 32'h34000080) $fatal(1,"unexpected write");
            end else begin
                left <= burst;
                from_header <= pa == 32'h34000040;
                from_pcm <= pa[31:14] == (32'h34010000 >> 14);
                from_rgb <= pa >= RGB0;
                if (pa == 32'h34000040) begin
                    if (burst !== 1) $fatal(1,"header length");
                end else begin
                    if (burst !== 32 || pa[7:0] !== 0) $fatal(1,"burst alignment");
                    if (pa[31:14] == (32'h34010000 >> 14)) begin
                        if (pa !== 32'h34010000 + blocks*256 || blocks >= head)
                            $fatal(1,"wrong PCM address");
                        offset <= blocks * 64;
                        blocks <= blocks + 1;
                    end else if (pa >= RGB0) begin
                        if (pa-native_base >= native_len || (ack!=5 && ack!=6 && ack!=8) ||
                            (pa>=RGB1) != ack[0]) $fatal(1,"truecolour DMA %h",pa);
                        offset <= pa-native_base;
                        limit <= native_len;
                    end else begin
                        slot <= pa >= ODD;
                        limit <= indexed_len;
                        offset <= pa - (pa >= ODD ? ODD : EVEN);
                        if (pa < EVEN || pa-(pa>=ODD ? ODD : EVEN) > indexed_len+768)
                            $fatal(1,"out-of-range DMA %h",pa);
                    end
                end
            end
        end
        ready <= 0;
        if (left && cycles%5 != 0) begin
            ready <= 1;
            left <= left-1;
            if (from_header) rdata <= {16'ha501,head,header};
            else if (from_pcm) begin
                rdata <= {stereo(offset+1),stereo(offset)};
                offset <= offset+2;
            end else begin
                if (from_rgb) begin
                    if (fixture && ack != 8)
                        for (k=0;k<8;k=k+1)
                            rdata[k*8 +: 8] <= limit == 1228800 ? rgb640[offset+k] : rgb800[offset+k];
                    else rdata <= {8'ha3,direct((offset>>2)+1),8'h50,direct(offset>>2)};
                end else if (offset >= limit)
                    rdata <= {8'd0,colour(slot,palette_ix+8'd1),8'd0,colour(slot,palette_ix)};
                else for (k=0;k<8;k=k+1) rdata[k*8 +: 8] <= pen(slot,offset+k);
                offset <= offset+8;
            end
        end
    end

    // Independent CE oracle. The first clock loads the request pipeline.
    integer frame,x,y,n,started,wide,pos;
    reg [23:0] expected;
    reg [27:0] old_pins;
    initial begin
        repeat (8) @(negedge clk);
        reset = 0;
    end
    initial begin
        @(negedge clk);
        for (frame=0;frame<8;frame=frame+1) begin
            started = cycles;
            wide = frame==1 || frame==2 || frame==4 || frame>=6;
            for (y=0;y<(wide ? 628 : 525);y=y+1)
                for (x=0;x<(wide ? 1056 : 800);x=x+1) begin
                    do begin
                        @(negedge clk);
                        if (!ce && cycles>2 && {timing_svga,de,hs,vs,rgb} !== old_pins)
                            $fatal(1,"pins changed while CE low");
                    end while (ce !== 1);
                    old_pins = {timing_svga,de,hs,vs,rgb};
                    n = y*(wide ? 1056 : 800)+x+1;
                    if (cycles-started !== (wide ? n : (n*100+62)/63))
                        $fatal(1,"wrong CE at frame %0d, (%0d,%0d)",frame,x,y);
                    if (timing_svga !== wide[0] ||
                        de !== (wide ? x<800 && y<600 : x<640 && y<480) ||
                        hs !== (wide ? x>=840 && x<968 : x>=656 && x<752) ||
                        vs !== (wide ? y>=601 && y<605 : y>=490 && y<492))
                        $fatal(1,"wrong raster at frame %0d, (%0d,%0d)",frame,x,y);
                    if (x==0 && y==0 && frame && ack !== frame+1)
                        $fatal(1,"missing frame-boundary ACK %h",ack);
                    if (de && frame) begin
                        pos = y*(wide ? 800 : 640)+x;
                        expected = frame==4 || frame==5 || frame==7 ? direct(pos) :
                                   colour(!frame[0],pen(!frame[0],pos));
                        if (!live || !vga || !indexed || svga !== wide[0] || rgb !== expected)
                            $fatal(1,"frame %0d, (%0d,%0d) rgb %h expected %h",frame,x,y,rgb,expected);
                    end else if (!de && rgb !== 0) $fatal(1,"blanking");
                    if (frame==4 && x==10 && y==12) head = 24;
                    if (x==143 && y==201) begin
                        case (frame)
                            0: header = 32'h53000002;
                            1: header = 32'h53000003;
                            2: header = 32'h44000004;
                            3: header = 32'h55000005;
                            4: header = 32'h54000006;
                            5: header = 32'h53000007;
                            6: header = 32'h55000008;
                        endcase
                    end
                end
            if (blanks !== frame+1 || profiles !== blanks) $fatal(1,"vblank/heartbeat count");
            $display("frame %0d OK, ticket=%0d samples=%0d",frame,ack,samples);
        end
        if (samples != 1536 || blocks != 24) $fatal(1,"missing samples");
        $display("PASS: VGA/SVGA indexed and truecolour, every pixel, 40 MHz CE, DDR stalls, 48 kHz PCM and profile flags");
        $finish;
    end
endmodule
