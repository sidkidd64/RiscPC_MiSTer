// SPDX-License-Identifier: GPL-3.0-or-later
`timescale 1ns/1ps
module test_link;
    reg clk = 0, reset = 1, vblank = 0;
    reg [10:0] ps2_key = 0;
    reg [24:0] ps2_mouse = 0;
    reg input_blocked = 0, force_stall = 0;
    reg [18:0] pixel_addr = 0;
    wire [9:0] pixel_x = 0;
    wire [8:0] pixel_y = 0;
    wire [23:0] pixel;
    wire [15:0] pcm_left, pcm_right;
    wire [2:0] kbd_leds, kbd_led_use;
    wire live, rd, wr, indexed, vga, svga;
    wire [28:0] addr;
    wire [7:0] burst;
    wire [63:0] wdata;
    reg [63:0] rdata = 0;
    reg ready = 0;
    integer cycles = 0;
    wire busy = (force_stall && wr) || cycles[2:0] < 3;
    reg stop_desktop = 0;
    reg start_desktop = 0;
    reg [13:0] profile = 0;
    wire launch_ready, launching;
    wire [2:0] launch_error;
    icebird_link dut (.*);
    always #12.5 clk = ~clk;

    // Model retained DDR contents at startup and two distinct RGB565 buffers.
    reg [31:0] header = 32'h41000019;
    reg [31:0] host_control = 32'h5c000000; // retained launcher echo
    // Both even slots come from QEMU. Fill the second indexed slot with a
    // pattern exercising every palette entry, byte lane and pixel nibble.
    localparam NPIX = 640*256, PAL = NPIX/2, LEN = PAL + 256;
    reg [7:0] picture [0:153599];
    reg [7:0] screen [0:LEN-1], ramp [0:LEN-1];
    integer fd, j;
    initial begin
        fd = $fopen("frame.rgb565","rb");
        if (!fd || $fread(picture,fd) != 153600) $fatal(1,"bad sender frame");
        $fclose(fd);
        fd = $fopen("frame.idx","rb");
        if (!fd || $fread(screen,fd) != LEN) $fatal(1,"bad indexed frame");
        $fclose(fd);
        for (j = 0; j < PAL; j = j+1)
            ramp[j] = {j[2:0],1'b1,j[2:0],1'b0} ^ {2{j[16:13]}};
        for (j = PAL; j < LEN; j = j+1) ramp[j] = 0;
        for (j = 0; j < 16; j = j+1) begin
            ramp[PAL+j*4]   = 8'h50+j;
            ramp[PAL+j*4+1] = 8'ha0+j;
            ramp[PAL+j*4+2] = 8'hf0+j;
        end
    end
    function automatic [15:0] sample(input odd, input integer n);
        sample = odd ? (n[15:0] ^ {16{n[16]}} ^ 16'hc1fb) :
                       {picture[2*n+1],picture[2*n]};
    endfunction

    function automatic [63:0] indexed_word(input odd, input integer n);
        integer k;
        for (k=0; k<8; k=k+1)
            indexed_word[8*k +: 8] = odd ? ramp[n*8+k] : screen[n*8+k];
    endfunction

    wire [31:0] pa = {addr,3'b000};
    wire [31:0] base = header[0] ? 32'h34080000 : 32'h34040000;
    integer left = 0, offset = 0, words = 0, heartbeats = 0, word_no = 0;
    integer profiles = 0;
    reg [31:0] profile_word;
    reg [31:0] seen [0:255];
    integer entries = 0, head = -1;
    reg fetching_header, slot, indexed_payload;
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
                if (burst !== 1) $fatal(1,"unexpected write burst");
                if (pa === 32'h34000000) begin
                    if (heartbeats != profiles) $fatal(1,"missing profile beacon");
                    if (wdata[63:32] !== 32'h52504346 || head < 0)
                        $fatal(1,"unexpected heartbeat %h",wdata);
                    if (heartbeats && tick === wdata[31:24]) $fatal(1,"stale heartbeat");
                    tick <= wdata[31:24];
                    ack <= wdata[23:0];
                    heartbeats <= heartbeats + 1;
                end else if (pa === 32'h34000008) begin
                    if (heartbeats != profiles+1 || wdata[63:24] !== {32'h5250434d,tick})
                        $fatal(1,"orphan or mistimed profile %h",wdata);
                    profile_word <= wdata[31:0];
                    profiles <= profiles+1;
                end else if (pa === 32'h34000080) begin
                    if (wdata[63:32] !== 32'h52504349 || wdata[31:0] !== entries ||
                        head+1 != entries) $fatal(1,"bad input publication %h",wdata);
                    head <= entries;
                end else begin
                    if (pa !== 32'h34000400 + (((entries+1)&127)*8) ||
                        head != entries || wdata[63:32] !== entries+1)
                        $fatal(1,"bad input slot %h %h",pa,wdata);
                    seen[entries+1] <= wdata[31:0];
                    entries <= entries + 1;
                end
            end else begin
                fetching_header <= pa == 32'h34000040;
                left <= burst;
                if (pa == 32'h34000040) begin
                    if (burst !== 1) $fatal(1,"header burst");
                    word_no <= 0;
                end else begin
                    if (burst !== 32 || pa !== base + word_no*8)
                        $fatal(1,"payload address %h burst %d word %d",pa,burst,words);
                    words <= words + burst;
                    offset <= word_no;
                    word_no <= word_no + burst;
                    indexed_payload <= header[31:24] == 8'h42;
                    slot <= pa[19];
                end
            end
        end
        // Data beats can arrive during BUSY, with gaps unrelated to BUSY.
        ready <= 0;
        if (left > 0 && cycles % 5 != 0) begin
            ready <= 1;
            left <= left - 1;
            rdata <= fetching_header ? {host_control,header} :
                indexed_payload ? indexed_word(slot,offset) :
                {sample(slot,offset*4+3),sample(slot,offset*4+2),
                 sample(slot,offset*4+1),sample(slot,offset*4)};
            offset <= offset + 1;
        end
    end

    task automatic blank;
        integer old;
        begin
            old = heartbeats;
            vblank = 1;
            @(negedge clk);
            vblank = 0;
            while (profiles == old) @(negedge clk);
            repeat (16) @(negedge clk);
        end
    endtask

    // One new echo, allowing at least one full header polling interval.
    task automatic echo(input [7:0] seq, input [7:0] code);
        begin
            blank();
            host_control = {8'h5c,tick,seq,code};
            repeat (18000) @(negedge clk);
        end
    endtask

    task automatic launcher;
        integer err;
        begin
            if (launch_ready !== 0 || profile_word[23:0] !== 24'h00c000)
                $fatal(1,"launcher armed from retained DDR");
            input_blocked = 1;
            profile = 14'h35d1; // MIDI, Persistent, ARM610, three SD slots, Profile on
            start_desktop = 1;
            repeat (3) @(negedge clk);
            start_desktop = 0;
            echo(0,0);
            echo(0,0);
            if (!launch_ready || profile_word[23:0] !== 24'h00c000)
                $fatal(1,"missing launcher or unexpected start");
            start_desktop = 1;
            @(negedge clk);
            if (launch_ready || !launching) $fatal(1,"Start did not disarm");
            profile = 0;
            vblank = 1;
            @(negedge clk);
            vblank = 0;
            while (!(wr && pa == 32'h34000008)) @(negedge clk);
            force_stall = 1;
            profile = 14'h0b00; // Temporary, IceModes at boot, SA128, HD4-46, RPC-JASDOOM, Profile off
            repeat (12) @(negedge clk);
            force_stall = 0;
            repeat (16) @(negedge clk);
            if (profile_word[23:0] !== 24'h01f5d1) $fatal(1,"Start snapshot torn");
            echo(0,0);
            echo(0,0);
            if (launch_ready || !launching) $fatal(1,"old ACK rearmed Start");
            echo(1,1);
            if (launch_ready) $fatal(1,"single echo rearmed Start");
            for (err=1; err<=5; err=err+1) begin
                echo(1,err);
                if (!launch_ready || launching || launch_error !== err[2:0] ||
                    profile_word[23:0] !== 24'h01f5d1)
                    $fatal(1,"retry code %d or duplicate Start",err);
            end
            start_desktop = 0;
            @(negedge clk);
            start_desktop = 1;
            @(negedge clk);
            start_desktop = 0;
            echo(2,0);
            echo(2,0);
            if (!launch_ready || launch_error !== 0 || profile_word[23:0] !== 24'h02ea00)
                $fatal(1,"failed to retry Start");
            repeat (29) blank();
            if (!launch_ready) $fatal(1,"early launcher expiry");
            repeat (230) begin
                blank();
                if (launch_ready) $fatal(1,"stale echo armed Start across tick wrap");
            end
            echo(2,0);
            echo(2,0);
            if (!launch_ready) $fatal(1,"supervisor reconnect");
            input_blocked = 0;
        end
    endtask

    task automatic scan(input odd);
        integer i;
        reg [15:0] s;
        for (i = 0; i < 76800; i = i+1) begin
            pixel_addr = i;
            @(negedge clk);
            s = sample(odd,i);
            if (live !== 1 || indexed !== 0 ||
                pixel !== {s[15:11],s[15:13],s[10:5],s[10:9],s[4:0],s[4:2]})
                $fatal(1,"front changed or bad RGB565 at %d got %h",i,pixel);
        end
    endtask

    task automatic scan_indexed(input odd);
        integer i, p;
        reg [3:0] idx;
        reg [23:0] expected;
        for (i = 0; i < NPIX; i = i+1) begin
            pixel_addr = i;
            @(negedge clk);
            if (odd) begin
                idx = i[3:0] ^ i[17:14];
                expected = {4'hf,idx,4'ha,idx,4'h5,idx};
            end else begin
                idx = screen[i/2] >> (4*(i%2));
                p = PAL + 4*idx;
                expected = {screen[p+2],screen[p+1],screen[p]};
            end
            if (live !== 1 || indexed !== 1 || pixel !== expected)
                $fatal(1,"indexed pixel %d got %h expected %h",i,pixel,expected);
        end
    endtask

    initial begin
        repeat (8) @(negedge clk);
        reset = 0;
        ps2_key = {~ps2_key[10],10'h21c};
        repeat (60000) @(negedge clk);
        blank();
        if (live !== 0 || words != 0) $fatal(1,"replayed stale startup frame");
        launcher();
        header = 32'h4100001a;
        repeat (90000) @(negedge clk);
        if (live !== 0 || words != 19200) $fatal(1,"early or missing first frame");
        blank();
        if (ack !== 24'h1a) $fatal(1,"first ACK %h",ack);
        if (launch_ready) $fatal(1,"armed during live session");
        start_desktop = 1;
        repeat (3) @(negedge clk);
        start_desktop = 0;
        host_control = 32'hdeadbeef;
        ps2_mouse = {~ps2_mouse[24],24'h720201};
        header = 32'h4100001b;
        scan(0); // Check the whole front while the next frame is arriving.
        if (words != 38400) $fatal(1,"missing second frame");
        blank();
        if (ack !== 24'h1b) $fatal(1,"second ACK %h",ack);
        if (profile_word[23:16] !== 2) $fatal(1,"accepted Start while live");
        scan(1);
        header = 32'h4100001c;
        while (words < 40000) @(negedge clk);
        header = 32'h4100001e; // Replace the publication during DMA.
        while (words < 57600) @(negedge clk);
        header = 0; // No replacement frame to accept.
        repeat (30000) @(negedge clk);
        blank();
        if (ack !== 24'h1b) $fatal(1,"ACKed inconsistent frame %h",ack);
        header = 32'h42000020;
        scan(1);
        if (words != 57600 + LEN/8) $fatal(1,"indexed length");
        blank();
        if (ack !== 24'h20) $fatal(1,"missing indexed ACK");
        if (head != 0) $fatal(1,"input while inactive or RGB565");
        // F12 is PS/2 set 2 code 07. Preserve its make and break across mouse traffic.
        ps2_key = {~ps2_key[10],10'h207};
        ps2_mouse = {~ps2_mouse[24],24'hfe0319};
        repeat (2) @(negedge clk);
        ps2_key = {~ps2_key[10],10'h007};
        repeat (100) @(negedge clk);
        if (head != 3 || seen[1] !== 32'h01000207 || seen[2] !== 32'h02fe0319 ||
            seen[3] !== 32'h01000007) $fatal(1,"input ordering / payload");
        input_blocked = 1;
        ps2_key = {~ps2_key[10],10'h207};
        repeat (50) @(negedge clk);
        input_blocked = 0;
        repeat (50) @(negedge clk);
        if (head != 4 || seen[4] !== 32'h03000000) $fatal(1,"OSD gating");
        $display("PASS: F12 make/break on DDR and OSD input gating");

        // A stalled write is immutable. Queued packets are discarded on
        // overflow and replaced by one release-all after the held write.
        force_stall = 1;
        ps2_key = {~ps2_key[10],10'h212};
        while (!wr) @(negedge clk);
        repeat (33) begin
            ps2_mouse = {~ps2_mouse[24],24'h000108};
            @(negedge clk);
        end
        force_stall = 0;
        repeat (100) @(negedge clk);
        if (head != 6 || seen[5] !== 32'h01000212 || seen[6] !== 32'h03000000)
            $fatal(1,"input FIFO overflow");
        repeat (128) begin
            ps2_mouse = {~ps2_mouse[24],24'h000108};
            repeat (32) @(negedge clk);
        end
        if (head != 134 || seen[134] !== 32'h02000108) $fatal(1,"ring wrap");
        header = 32'h42000021;
        scan_indexed(0); // Keep the front palette intact as well as pixels.
        if (words != 57600 + 2*(LEN/8)) $fatal(1,"second indexed length");
        // A pending frame must swap even when an input write stalls at blank.
        force_stall = 1;
        ps2_key = {~ps2_key[10],10'h229};
        while (!wr) @(negedge clk);
        vblank = 1;
        @(negedge clk);
        vblank = 0;
        force_stall = 0;
        repeat (80) @(negedge clk);
        if (head != 135 || seen[135] !== 32'h01000229) $fatal(1,"pending input");
        if (ack !== 24'h21) $fatal(1,"missing second indexed ACK");
        header = 32'h41000022;
        scan_indexed(1);
        blank();
        if (ack !== 24'h22) $fatal(1,"missing RGB565 return ACK");
        scan(0);
        if (head != 136 || seen[136] !== 32'h03000000) $fatal(1,"stream release");
        header = 32'h42000024;
        scan(0);
        blank();
        if (ack !== 24'h24) $fatal(1,"missing indexed restart");
        header = 32'h42000025;
        while (!(left > 4 && !fetching_header)) @(negedge clk);
        ps2_key = {~ps2_key[10],10'h233};
        repeat (40000) @(negedge clk);
        if (head != 137 || seen[137] !== 32'h01000233) $fatal(1,"input during DMA");
        blank();
        if (ack !== 24'h25) $fatal(1,"copy interrupted by input");
        // The Stop action works inside the OSD, after release-all. Hold
        // the action high and stall DDR to verify one immutable event.
        input_blocked = 1;
        repeat (60) @(negedge clk);
        force_stall = 1;
        stop_desktop = 1;
        repeat (90) @(negedge clk);
        force_stall = 0;
        repeat (150) @(negedge clk);
        stop_desktop = 0;
        if (head != 139 || seen[138] !== 32'h03000000 || seen[139] !== 32'h04000000)
            $fatal(1,"OSD stop lost or repeated");
        input_blocked = 0;
        repeat (50) @(negedge clk);
        repeat (40) blank();
        if (live !== 0) $fatal(1,"no fallback on sender timeout");
        if (head != 140 || seen[140] !== 32'h03000000) $fatal(1,"timeout release");
        echo(2,0);
        echo(2,0);
        if (!launch_ready || profiles != heartbeats) $fatal(1,"launcher after Stop");
        $display("PASS: OSD RPCM MIDI on/off, persistent/temporary, floppy, SD and JASDOOM snapshots, busy, duplicate suppression, retry, live lockout, stale echo and tick wrap");
        $display("PASS: DDR stalls, stale startup, RGB565, indexed pixels and palette, vblank flips, ACK, race and timeout, input ring, OSD stop and overflow");
        $finish;
    end
endmodule
