// SPDX-License-Identifier: GPL-3.0-or-later
// One outstanding Avalon request. The HPS publishes a ticket only after
// completing a frame. Acknowledge only after the video bank has switched.
module icebird_link (
    input  wire clk, reset, vblank,
    input  wire [10:0] ps2_key,
    input  wire [24:0] ps2_mouse,
    input  wire input_blocked,
    input  wire [18:0] pixel_addr,
    output wire [23:0] pixel,
    output wire live, indexed, vga,
    output wire [28:0] addr,
    output wire [7:0] burst,
    output wire rd, wr,
    output reg  [63:0] wdata,
    input  wire busy, ready,
    input  wire [63:0] rdata
);
    // Byte addresses. The 64-bit DDR port takes bits 31..3.
    localparam [31:0] STATUS = 32'h34000000, HEADER = 32'h34000040,
                     INPUT_HEAD = 32'h34000080, INPUT_RING = 32'h34000400,
                     EVEN_BUF = 32'h34040000, ODD_BUF = 32'h34080000,
                     EVEN_VGA = 32'h34100000, ODD_VGA = 32'h34180000;
    localparam [3:0] IDLE=0, BEACON=1, REQUEST=2, HEADER_DATA=3,
                     READ_BLOCK=4, COPY=5, CHECK=6, CHECK_DATA=7,
                     WRITE_EVENT=8, WRITE_HEAD=9, SCAN_REQ=10, SCAN_COPY=11;
    reg [3:0] state = IDLE;
    reg [23:0] ack;
    reg [31:0] last_header;
    wire [23:0] ticket = last_header[23:0];
    // RGB565 and boot modes are double-buffered on chip. At 8 bpp the
    // DDR slots are the two video banks. Fetch the new palette in advance,
    // latch the slot at blank and prefetch the pixels through a 16 KiB FIFO.
    wire loading_vga = last_header[31:24] == 8'h44;
    wire [31:0] base = loading_vga ?
            ((ticket[0] ? ODD_VGA : EVEN_VGA) + 32'd307200) :
            (ticket[0] ? ODD_BUF : EVEN_BUF);
    reg front_vga, restart_scan, scan_slot, resume_copy;
    reg [15:0] fetched, consumed;
    wire [31:0] scan_base = scan_slot ? ODD_VGA : EVEN_VGA;
    wire scan_busy = state == SCAN_REQ || state == SCAN_COPY;
    wire need_pixels = front_vga && live && fetched < 16'd38400 &&
                       fetched <= consumed + 16'd2016;
    assign vga = front_vga;
    wire loading_indexed = last_header[31:24] == 8'h42;
    reg primed, front, front_indexed, notify_hps;
    reg frame_pending, init_head;
    reg [31:0] event_seq;
    reg [7:0] tick;
    reg [4:0] age;
    reg [13:0] delay_count;
    reg [14:0] word_no;
    wire accept_word = state == COPY && ready;
    assign live = age < 30;
    assign indexed = front_indexed;
    assign rd = state == REQUEST || state == READ_BLOCK || state == CHECK || state == SCAN_REQ;
    assign wr = state == BEACON || state == WRITE_EVENT || state == WRITE_HEAD;
    assign burst = (scan_busy || state == READ_BLOCK || state == COPY) ? 8'd32 : 8'd1;
    assign addr = state == WRITE_EVENT ? {INPUT_RING[31:10],event_seq[6:0]} :
                  state == WRITE_HEAD ? INPUT_HEAD[31:3] :
                  state == BEACON ? STATUS[31:3] :
                  scan_busy ? scan_base[31:3] + {13'd0,fetched[15:5],5'b0} :
                  (state == READ_BLOCK || state == COPY) ?
                  (base[31:3] + {14'b0,word_no[14:5],5'b0}) : HEADER[31:3];

    // hps_io serializes keyboard and mouse packets on this clock. Track both
    // toggles while masked so menu input cannot be replayed on return.
    reg key_toggle, mouse_toggle, was_enabled;
    wire enabled = live && indexed && !input_blocked;
    wire key_edge = key_toggle != ps2_key[10];
    wire mouse_edge = mouse_toggle != ps2_mouse[24];
    wire incoming = enabled && (key_edge || mouse_edge);
    reg [31:0] fifo [0:31];
    reg [5:0] put, take;
    wire full = put == {~take[5],take[4:0]};
    wire flush = (was_enabled && !enabled) || (full && incoming);
    wire dequeue = state == IDLE && !init_head && !notify_hps &&
                   put != take && !flush;

    always @(posedge clk) begin
        key_toggle <= ps2_key[10];
        mouse_toggle <= ps2_mouse[24];
        was_enabled <= enabled;
        if (reset) begin
            put <= 0;
            take <= 0;
            was_enabled <= 0;
        end else if (flush) begin
            // Discard all unissued input. An in-flight transfer is already
            // latched in wdata. Follow it with one release-all notification.
            put <= 1;
            take <= 0;
            fifo[0] <= 32'h03000000;
        end else begin
            if (incoming) begin
                fifo[put[4:0]] <= key_edge ? {8'h01,14'd0,ps2_key[9:0]} :
                                               {8'h02,ps2_mouse[23:0]};
                put <= put + 1'd1;
                if (key_edge && mouse_edge) mouse_toggle <= mouse_toggle;
            end
            if (dequeue) take <= take + 1'd1;
        end
    end

    // The full-wrapping FIFO uses absolute 64-bit pixel word indices.
    // Never prefetch over a partially consumed word. Blank pixels have
    // address 0. A missed scan deadline blanks the late pixels only.
    (* ramstyle = "M10K" *) reg [63:0] stream [0:2047];
    reg [47:0] vga_palette [0:255];
    reg [63:0] group8;
    reg valid8;
    always @(posedge clk) begin
        if (state == SCAN_COPY && ready)
            stream[fetched[10:0]] <= rdata;
        if (accept_word && loading_vga)
            vga_palette[{~front,word_no[6:0]}] <= {rdata[55:32],rdata[23:0]};
        group8 <= stream[pixel_addr[13:3]];
        valid8 <= pixel_addr[18:3] < fetched;
    end

    // Two full banks. The scanout port is never held up by DDR latency.
    (* ramstyle = "M10K" *) reg [63:0] frames [0:38399];
    wire [15:0] write_index = {1'b0,word_no} + (front ? 16'd0 : 16'd19200);
    wire [14:0] scan_word = indexed ? {1'b0,pixel_addr[17:4]} : pixel_addr[16:2];
    wire [15:0] read_index = {1'b0,scan_word} + (front ? 16'd19200 : 16'd0);
    reg [63:0] scan;
    reg [3:0] lane;
    // A 640x256 image uses 10,240 words at 16 pixels per word. Its last
    // burst contains 16 packed 0x00RRGGBB entries followed by padding.
    // Keep a palette for each bank so a palette change cannot tear.
    reg [47:0] palette [0:15];
    wire in_palette = loading_indexed && word_no >= 15'd10240;
    always @(posedge clk) begin
        if (accept_word && !in_palette && !loading_vga) frames[write_index] <= rdata;
        if (accept_word && in_palette && word_no < 15'd10248)
            palette[{~front,word_no[2:0]}] <= {rdata[55:32],rdata[23:0]};
        scan <= frames[read_index];
        lane <= pixel_addr[3:0];
    end
    wire [15:0] direct = scan[lane[1:0]*16 +: 16];
    wire [3:0] pen = scan[lane*4 +: 4];
    wire [47:0] pair_rgb = palette[{front,pen[3:1]}];
    wire [7:0] pen8 = group8[lane[2:0]*8 +: 8];
    wire [47:0] colours8 = vga_palette[{front,pen8[7:1]}];
    wire [23:0] rgb8 = pen8[0] ? colours8[47:24] : colours8[23:0];
    assign pixel = vga ? (valid8 ? rgb8 : 24'd0) :
                   indexed ? (pen[0] ? pair_rgb[47:24] : pair_rgb[23:0]) :
                   {direct[15:11],direct[15:13],direct[10:5],direct[10:9],
                    direct[4:0],direct[4:2]};

    // reset is only the MiSTer system reset, paired with the framework's
    // DDR terminator. OSD changes never cancel a burst.
    always @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            tick <= 0;
            ack <= 0;
            front <= 0;
            front_indexed <= 0;
            front_vga <= 0;
            fetched <= 0;
            consumed <= 0;
            restart_scan <= 0;
            resume_copy <= 0;
            scan_slot <= 0;
            primed <= 0;
            frame_pending <= 0;
            init_head <= 1;
            event_seq <= 0;
            last_header <= 0;
            age <= 30;
            notify_hps <= 0;
            delay_count <= 0;
            word_no <= 0;
            wdata <= 0;
        end else begin
            if (front_vga && &pixel_addr[2:0]) consumed <= pixel_addr[18:3] + 1'd1;
            if (vblank) begin
                // An outstanding burst owns its address until it finishes.
                // Reset the FIFO only after returning to IDLE.
                restart_scan <= 1;
                consumed <= 0;
                tick <= tick + 1'd1;
                notify_hps <= 1;
                // Commit even if a single-word input write is stalled. No new
                // header is requested while this bank is waiting to flip.
                if (frame_pending) begin
                    front <= ~front;
                    front_indexed <= loading_indexed || loading_vga;
                    front_vga <= loading_vga;
                    age <= 0;
                    ack <= ticket;
                    frame_pending <= 0;
                end else if (age < 30) age <= age + 1'd1;
            end
            if (delay_count != 0) delay_count <= delay_count - 1'd1;

            case (state)
                IDLE: begin
                    if (init_head) begin
                        wdata <= {32'h52504349,32'd0};
                        init_head <= 0;
                        state <= WRITE_HEAD;
                    end else if (notify_hps) begin
                        notify_hps <= vblank;
                        wdata <= {32'h52504344,tick,ack};
                        state <= BEACON;
                    end else if (dequeue) begin
                        event_seq <= event_seq + 32'd1;
                        wdata <= {event_seq + 32'd1,fifo[take[4:0]]};
                        state <= WRITE_EVENT;
                    end else if (restart_scan && !vblank) begin
                        fetched <= 0;
                        scan_slot <= ack[0];
                        restart_scan <= 0;
                    end else if (need_pixels && !vblank) begin
                        state <= SCAN_REQ;
                    end else if (resume_copy) begin
                        resume_copy <= 0;
                        state <= READ_BLOCK;
                    end else if (!frame_pending && !delay_count) state <= REQUEST;
                end
                // Commit the slot before the producer index, one write each.
                WRITE_EVENT: if (!busy) begin
                    wdata <= {32'h52504349,event_seq};
                    state <= WRITE_HEAD;
                end
                WRITE_HEAD: if (!busy) state <= IDLE;
                BEACON: if (!busy) state <= IDLE;
                SCAN_REQ: if (!busy) state <= SCAN_COPY;
                SCAN_COPY: if (ready) begin
                    fetched <= fetched + 1'd1;
                    if (&fetched[4:0]) state <= IDLE;
                end
                REQUEST: if (!busy) state <= HEADER_DATA;
                HEADER_DATA: if (ready) begin
                    // Ignore the initial DDR contents, even if a previous
                    // run left a valid ticket in memory.
                    primed <= 1;
                    last_header <= rdata[31:0];
                    if (primed && rdata[31:0] != last_header && rdata[23:0] != 0 &&
                        (rdata[31:24] == 8'h41 || rdata[31:24] == 8'h42 ||
                         rdata[31:24] == 8'h44)) begin
                        word_no <= 0;
                        state <= READ_BLOCK;
                    end else begin
                        delay_count <= 14'h3fff;
                        state <= IDLE;
                    end
                end
                READ_BLOCK: if (!busy) state <= COPY;
                COPY: if (ready) begin
                    if (word_no == (loading_vga ? 15'd127 :
                                    loading_indexed ? 15'd10271 : 15'd19199))
                        state <= CHECK;
                    else begin
                        word_no <= word_no + 1'd1;
                        if (&word_no[4:0]) begin
                            if (front_vga) begin
                                resume_copy <= 1;
                                state <= IDLE;
                            end else state <= READ_BLOCK;
                        end
                    end
                end
                CHECK: if (!busy) state <= CHECK_DATA;
                CHECK_DATA: if (ready) begin
                    frame_pending <= rdata[31:0] == last_header;
                    state <= IDLE;
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
