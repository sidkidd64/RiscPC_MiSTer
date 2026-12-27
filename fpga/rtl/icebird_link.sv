// SPDX-License-Identifier: GPL-3.0-or-later
// One outstanding Avalon request. The HPS publishes a ticket only after
// completing a frame. Acknowledge only after the video bank has switched.
module icebird_link (
    input  wire clk, reset, vblank,
    input  wire [10:0] ps2_key,
    input  wire [24:0] ps2_mouse,
    input  wire input_blocked, stop_desktop,
    input  wire start_desktop,
    input  wire [13:0] profile,
    output wire launch_ready,
    output wire [2:0] launch_error,
    output reg  launching,
    output wire [2:0] kbd_leds, kbd_led_use,
    output wire [15:0] pcm_left, pcm_right,
    input  wire [18:0] pixel_addr,
    input  wire [9:0] pixel_x,
    input  wire [8:0] pixel_y,
    output wire [23:0] pixel,
    output wire live, indexed, vga, svga,
    output wire [28:0] addr,
    output wire [7:0] burst,
    output wire rd, wr,
    output reg  [63:0] wdata,
    input  wire busy, ready,
    input  wire [63:0] rdata
);
    // Byte addresses. The 64-bit DDR port takes bits 31..3.
    localparam [31:0] STATUS = 32'h34000000, PROFILE = 32'h34000008,
                     HEADER = 32'h34000040,
                     INPUT_HEAD = 32'h34000080, INPUT_RING = 32'h34000400,
                     PCM_BASE = 32'h34010000,
                     EVEN_BUF = 32'h34040000, ODD_BUF = 32'h34080000,
                     EVEN_VGA = 32'h34100000, ODD_VGA = 32'h34180000,
                     EVEN_RGB = 32'h34200000, ODD_RGB = 32'h34400000;
    localparam [3:0] IDLE=0, BEACON=1, REQUEST=2, HEADER_DATA=3,
                     READ_BLOCK=4, COPY=5, CHECK=6, CHECK_DATA=7,
                     WRITE_EVENT=8, WRITE_HEAD=9, SCAN_REQ=10, SCAN_COPY=11,
                     PCM_REQ=12, PCM_COPY=13, WRITE_PROFILE=14;
    reg [3:0] state = IDLE;
    reg [23:0] ack;
    reg [31:0] last_header;
    wire [23:0] ticket = last_header[23:0];
    // Both native resolutions stream through a 16 KiB FIFO. Indexed
    // frames in the 512 KiB slots have palettes immediately after the
    // pixels. Truecolour uses separate 2 MiB slots with no palette.
    wire loading_rgb = last_header[31:24] == 8'h54 || last_header[31:24] == 8'h55;
    wire loading_svga = last_header[31:24] == 8'h53 || last_header[31:24] == 8'h55;
    // 0x56 uses the 640x480 indexed frame size but each 16-bit VIDC20
    // pixel supplies two adjacent columns. Only the metadata size differs.
    wire loading_raw = last_header[31:24] == 8'h56;
    wire loading_vga = last_header[31:24] == 8'h44 || loading_svga || loading_rgb || loading_raw;
    wire [31:0] base = loading_vga ?
            ((ticket[0] ? ODD_VGA : EVEN_VGA) + (loading_svga ? 32'd480000 : 32'd307200)) :
            (ticket[0] ? ODD_BUF : EVEN_BUF);
    reg front_vga, front_svga, front_rgb, front_raw, restart_scan, scan_slot, scan_rgb, resume_copy;
    reg [17:0] fetched, consumed;
    // Hold the old address even if the front format changes while a
    // scan request is stalled. Both selectors reload on restart_scan.
    wire [31:0] scan_base = scan_rgb ? (scan_slot ? ODD_RGB : EVEN_RGB) :
                                       (scan_slot ? ODD_VGA : EVEN_VGA);
    wire scan_busy = state == SCAN_REQ || state == SCAN_COPY;
    wire [17:0] scan_words = front_rgb ? (front_svga ? 18'd240000 : 18'd153600) :
                                        (front_svga ? 18'd60000 : 18'd38400);
    wire need_pixels = front_vga && live && fetched < scan_words &&
                       fetched <= consumed + 18'd2016;
    // Only let scanout jump the audio queue while the stream buffer
    // is below one quarter full. In SVGA RGB this is 1024 pixels.
    wire urgent_scan = need_pixels && fetched < consumed + 18'd512;
    assign vga = front_vga;
    assign svga = front_svga;
    wire loading_indexed = last_header[31:24] == 8'h42;
    reg primed, front, front_indexed, notify_hps;
    reg frame_pending, init_head;
    reg [31:0] event_seq;
    reg [7:0] tick;
    reg [4:0] age;
    reg [13:0] delay_count;
    reg [14:0] word_no;
    wire accept_word = state == COPY && ready;

    // Audio is independent of video tickets. HPS appends a 32-bit control
    // word in the top half of HEADER: A5, keyboard LEDs, session, head.
    // The 16 KiB ring holds 64 blocks of 64 signed stereo samples.
    reg [31:0] control;
    reg [15:0] pcm_block;
    reg [11:0] pcm_put, pcm_take;
    reg [11:0] pcm_counter;
    reg [31:0] pcm_out;
    reg pcm_running, pcm_pair_valid;
    wire pcm_busy = state == PCM_REQ || state == PCM_COPY;
    wire control_valid = live && indexed && control[31:24] == 8'ha5;
    wire [11:0] level = pcm_put - pcm_take;
    wire [15:0] blocks = control[15:0] - pcm_block;
    wire [15:0] new_blocks = rdata[47:32] - pcm_block;
    wire need_pcm = control_valid && blocks != 0 && blocks < 48 && level <= 1984;
    assign kbd_leds = control[23:21];
    assign kbd_led_use = {3{control_valid && !input_blocked}};
    // SoundDMA linear words have signed left in 31:16, right in 15:0.
    // Leave 6 dB headroom before the framework's mixer and low-pass filter.
    assign pcm_left  = control_valid ? {pcm_out[31],pcm_out[31:17]} : 16'd0;
    assign pcm_right = control_valid ? {pcm_out[15],pcm_out[15:1]}  : 16'd0;
    (* ramstyle = "M10K" *) reg [63:0] pcm_fifo [0:1023];
    reg [63:0] pcm_pair;
    always @(posedge clk) begin
        if (state == PCM_COPY && ready) pcm_fifo[pcm_put[10:1]] <= rdata;
        pcm_pair <= pcm_fifo[pcm_take[10:1]];
        pcm_pair_valid <= level != 0;
    end
    // 40 MHz x 3/2500 = 48 kHz independent of raster timing. A 1024-frame prefill absorbs scheduler
    // jitter. An underrun mutes the output until the buffer fills again.
    always @(posedge clk) begin
        if (reset) begin
            control <= 0;
            pcm_counter <= 0;
            pcm_block <= 0;
            pcm_put <= 0;
            pcm_take <= 0;
            pcm_out <= 0;
            pcm_running <= 0;
        end else begin
            if (state == PCM_COPY && ready) begin
                pcm_put <= pcm_put + 2'd2;
                if (&pcm_put[5:1]) pcm_block <= pcm_block + 1'd1;
            end
            if (pcm_counter >= 12'd2497) begin
                pcm_counter <= pcm_counter - 12'd2497;
                if (pcm_pair_valid && level != 0 && (pcm_running || level >= 1024)) begin
                    pcm_out <= pcm_take[0] ? pcm_pair[63:32] : pcm_pair[31:0];
                    pcm_take <= pcm_take + 1'd1;
                    pcm_running <= 1;
                end else begin
                    pcm_out <= 0;
                    pcm_running <= 0;
                end
            end else pcm_counter <= pcm_counter + 12'd3;
            if (state == HEADER_DATA && ready) begin
                control <= rdata[63:32];
                // Discard retained DDR contents at startup/reattach.
                // Never cancel an outstanding Avalon request.
                if (!control_valid || rdata[63:56] != 8'ha5 ||
                    control[20:16] != rdata[52:48] || new_blocks >= 48) begin
                    pcm_block <= rdata[47:32];
                    pcm_put <= 0;
                    pcm_take <= 0;
                    pcm_running <= 0;
                    pcm_out <= 0;
                end
            end
        end
    end

    assign live = age < 30;
    assign indexed = front_indexed;

    // The launcher owns the upper HEADER word only while waiting at the
    // test card. It echoes the profile tick and acknowledges launch_seq.
    // Require two distinct, recent echoes. A retained DDR word must never
    // arm Start, even when the 8-bit tick wraps back to its old value.
    reg [7:0] launch_seq, last_echo;
    reg [13:0] captured;
    reg echo_seen, armed, start_held;
    wire [7:0] echo_age = tick - control[23:16];
    wire valid_echo = !live && control[31:24] == 8'h5c &&
                      control[15:8] == launch_seq && control[7:0] <= 5 &&
                      echo_age < 30;
    assign launch_ready = armed && valid_echo;
    assign launch_error = launch_ready ? control[2:0] : 3'd0;

    always @(posedge clk) begin
        if (reset) begin
            launch_seq <= 0;
            captured <= 0;
            start_held <= 0;
            launching <= 0;
            last_echo <= 0;
            echo_seen <= 0;
            armed <= 0;
        end else begin
            start_held <= start_desktop;
            last_echo <= control[23:16];
            echo_seen <= valid_echo;
            if (!valid_echo) armed <= 0;
            else if (echo_seen && last_echo != control[23:16]) armed <= 1;
            if (live || launch_ready) launching <= 0;
            // Freeze the complete cold-boot choice until the next request.
            // Advancing the sequence immediately invalidates the old ACK.
            if (launch_ready && start_desktop && !start_held) begin
                launch_seq <= launch_seq + 1'd1;
                captured <= profile;
                launching <= 1;
                armed <= 0;
            end
        end
    end

    assign rd = state == REQUEST || state == READ_BLOCK || state == CHECK ||
                state == SCAN_REQ || state == PCM_REQ;
    assign wr = state == BEACON || state == WRITE_PROFILE ||
                state == WRITE_EVENT || state == WRITE_HEAD;
    assign burst = (scan_busy || pcm_busy || state == READ_BLOCK || state == COPY) ? 8'd32 : 8'd1;
    assign addr = state == WRITE_EVENT ? {INPUT_RING[31:10],event_seq[6:0]} :
                  state == WRITE_HEAD ? INPUT_HEAD[31:3] :
                  state == BEACON ? STATUS[31:3] :
                  state == WRITE_PROFILE ? PROFILE[31:3] :
                  pcm_busy ? {PCM_BASE[31:14],pcm_block[5:0],5'b0} :
                  scan_busy ? scan_base[31:3] + {11'd0,fetched[17:5],5'b0} :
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
    // Stop is a host command. Keep it outside the keyboard FIFO so
    // opening the OSD or disabling input cannot discard it.
    reg stop_held, stop_pending;
    wire dequeue = !stop_pending && state == IDLE && !init_head && !notify_hps &&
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
    // Both formats share one double-buffered palette. A burst beat
    // carries two entries. VGA indices are common to all channels, but
    // VIDC20 selects the three components independently at scan time.
    reg [15:0] red_pair [0:255], green_pair [0:255], blue_pair [0:255];
    wire [7:0] pal_write = {~front,word_no[6:0]};
    // The raw palette uses the guest's 00BBGGRR order. Existing indexed
    // clients continue to send their normal 00RRGGBB entries.
    wire [15:0] low_pair = {rdata[39:32],rdata[7:0]};
    wire [15:0] high_pair = {rdata[55:48],rdata[23:16]};
    wire [17:0] stream_word = front_rgb ? pixel_addr[18:1] : {2'b0,pixel_addr[18:3]};
    reg [63:0] group_pixels;
    reg valid_pixels;
    always @(posedge clk) begin
        if (state == SCAN_COPY && ready)
            stream[fetched[10:0]] <= rdata;
        if (accept_word && loading_vga && word_no < 128) begin
            red_pair[pal_write] <= loading_raw ? low_pair : high_pair;
            green_pair[pal_write] <= {rdata[47:40],rdata[15:8]};
            blue_pair[pal_write] <= loading_raw ? high_pair : low_pair;
        end
        group_pixels <= stream[stream_word[10:0]];
        valid_pixels <= stream_word < fetched;
    end

    // The next burst holds cursor X and the three RGB pens. The final
    // 15 bursts contain a complete 32x480, 2-bit cursor strip, clipped
    // vertically by the HPS. Commit all metadata with the same vblank
    // flip as the FIFO slot, never while a packet is still being checked.
    (* ramstyle = "M10K" *) reg [63:0] cursor_shape [0:1023];
    reg [9:0] cursor_x [0:1];
    reg [23:0] cursor_1 [0:1], cursor_2 [0:1], cursor_3 [0:1];
    reg [63:0] cursor_row;
    reg [9:0] cursor_dx;
    wire [8:0] cursor_wr = word_no[8:0] - 9'd160;
    always @(posedge clk) begin
        if (accept_word && loading_raw) begin
            if (word_no == 128) begin
                cursor_x[~front] <= rdata[9:0];
                cursor_1[~front] <= rdata[55:32];
            end
            if (word_no == 129) begin
                cursor_2[~front] <= rdata[23:0];
                cursor_3[~front] <= rdata[55:32];
            end
            if (word_no >= 160)
                cursor_shape[{~front,cursor_wr}] <= rdata;
        end
        // 10-bit modular difference is exact for X in -31..320 and
        // columns in 0..319. The off-screen sentinel X=320 never hits.
        cursor_dx <= pixel_x - cursor_x[front];
        cursor_row <= cursor_shape[{front,pixel_y}];
    end
    wire [1:0] cursor_pen = cursor_row[cursor_dx[4:0]*2 +: 2];
    wire cursor_hit = front_raw && !cursor_dx[9:5] && |cursor_pen;
    wire [23:0] cursor_colour = cursor_pen == 1 ? cursor_1[front] :
                                cursor_pen == 2 ? cursor_2[front] : cursor_3[front];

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
    wire [7:0] pen8 = group_pixels[lane[2:0]*8 +: 8];
    wire [15:0] raw_pixel = group_pixels[lane[2:1]*16 +: 16];
    wire [7:0] r_idx = front_raw ? raw_pixel[7:0] : pen8;
    wire [7:0] g_idx = front_raw ? raw_pixel[11:4] : pen8;
    wire [7:0] b_idx = front_raw ? raw_pixel[15:8] : pen8;
    wire [15:0] reds = red_pair[{front,r_idx[7:1]}];
    wire [15:0] greens = green_pair[{front,g_idx[7:1]}];
    wire [15:0] blues = blue_pair[{front,b_idx[7:1]}];
    wire [23:0] lut_rgb = {r_idx[0] ? reds[15:8] : reds[7:0],
                           g_idx[0] ? greens[15:8] : greens[7:0],
                           b_idx[0] ? blues[15:8] : blues[7:0]};
    wire [23:0] rgb8 = cursor_hit ? cursor_colour : lut_rgb;
    wire [23:0] rgb32 = lane[0] ? group_pixels[55:32] : group_pixels[23:0];
    assign pixel = vga ? (valid_pixels ? (front_rgb ? rgb32 : rgb8) : 24'd0) :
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
            front_svga <= 0;
            front_rgb <= 0;
            front_raw <= 0;
            fetched <= 0;
            consumed <= 0;
            restart_scan <= 0;
            resume_copy <= 0;
            scan_slot <= 0;
            scan_rgb <= 0;
            primed <= 0;
            frame_pending <= 0;
            init_head <= 1;
            stop_held <= 0;
            stop_pending <= 0;
            event_seq <= 0;
            last_header <= 0;
            age <= 30;
            notify_hps <= 0;
            delay_count <= 0;
            word_no <= 0;
            wdata <= 0;
        end else begin
            stop_held <= stop_desktop;
            if (stop_desktop && !stop_held) stop_pending <= 1;
            if (front_vga && (front_rgb ? pixel_addr[0] : &pixel_addr[2:0]))
                consumed <= stream_word + 1'd1;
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
                    front_svga <= loading_svga;
                    front_rgb <= loading_rgb;
                    front_raw <= loading_raw;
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
                        wdata <= {32'h52504346,tick,ack};
                        state <= BEACON;
                    end else if (stop_pending) begin
                        stop_pending <= 0;
                        event_seq <= event_seq + 32'd1;
                        wdata <= {event_seq + 32'd1,32'h04000000};
                        state <= WRITE_EVENT;
                    end else if (dequeue) begin
                        event_seq <= event_seq + 32'd1;
                        wdata <= {event_seq + 32'd1,fifo[take[4:0]]};
                        state <= WRITE_EVENT;
                    end else if (restart_scan && !vblank) begin
                        fetched <= 0;
                        scan_slot <= ack[0];
                        scan_rgb <= front_rgb;
                        restart_scan <= 0;
                    end else if (need_pixels && !vblank && (urgent_scan || !need_pcm)) begin
                        state <= SCAN_REQ;
                    end else if (need_pcm) begin
                        state <= PCM_REQ;
                    end else if (resume_copy) begin
                        resume_copy <= 0;
                        state <= READ_BLOCK;
                    end else if (!delay_count) state <= REQUEST;
                end
                // Commit the slot before the producer index, one write each.
                WRITE_EVENT: if (!busy) begin
                    wdata <= {32'h52504349,event_seq};
                    state <= WRITE_HEAD;
                end
                WRITE_HEAD: if (!busy) state <= IDLE;
                BEACON: if (!busy) begin
                    // Pair RPCM with the committed heartbeat, including if
                    // vblank occurred again during a stalled STATUS write.
                    // Bit 15 advertises 0x53, bit 14 advertises 0x54/0x55.
                    // RPCM bit 8 is the captured :4 write mode. With RPCW
                    // it was a live CPU bit and must never authorize writes.
                    // RPCM implies VIDC16. Bit 7 carries MIDI enable.
                    // Bits 13:0 come from this same Start edge.
                    wdata <= {32'h5250434d,wdata[31:24],launch_seq,
                              2'b11,captured[8:7],captured[11:9],captured[12],captured[13],captured[6:0]};
                    state <= WRITE_PROFILE;
                end
                WRITE_PROFILE: if (!busy) state <= IDLE;
                PCM_REQ: if (!busy) state <= PCM_COPY;
                PCM_COPY: if (ready && &pcm_put[5:1]) state <= IDLE;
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
                    // Keep polling the upper word during a pending flip.
                    // The pending bank's video ticket is immutable.
                    if (!frame_pending) last_header <= rdata[31:0];
                    if (!frame_pending && primed && rdata[31:0] != last_header && rdata[23:0] != 0 &&
                        (rdata[31:24] == 8'h41 || rdata[31:24] == 8'h42 ||
                         rdata[31:24] == 8'h44 || rdata[31:24] == 8'h53 ||
                         rdata[31:24] == 8'h54 || rdata[31:24] == 8'h55 ||
                         rdata[31:24] == 8'h56)) begin
                        word_no <= 0;
                        // Truecolour needs only the matching header check.
                        state <= (rdata[31:24] == 8'h54 || rdata[31:24] == 8'h55)
                                 ? CHECK : READ_BLOCK;
                    end else begin
                        delay_count <= 14'h3fff;
                        state <= IDLE;
                    end
                end
                READ_BLOCK: if (!busy) state <= COPY;
                COPY: if (ready) begin
                    if (word_no == (loading_raw ? 15'd639 : loading_vga ? 15'd127 :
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
