/* Mednafen - Multi-system Emulator
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

/* The serial port, SIO1, and the link cable that joins two consoles at it.
 *
 * The port: an 8-byte receive FIFO, a transmit holding register and shift
 * register, DTR and RTS out and DSR and CTS in (the cable crosses them),
 * and its interrupt (I_STAT bit 8). A byte takes its bits (start, 5 to 8
 * data, parity, stop) times the baud reload value times the MODE factor
 * in system clocks.
 *
 * The cable: the frontend's link bus (RETRO_ENVIRONMENT_GET_LINK_INTERFACE)
 * with protocol "psx-sio", whose payloads RetroXR's pcsx_rearmed
 * (frontend/sio1_netlink.c) defined: 8 bytes, byte 0 the kind (1 a byte
 * off the wire, stamped when it has arrived whole; 2 the sender's DTR
 * (bit 0) and RTS (bit 1)), byte 1 the sender's index on the bus, byte 4
 * the value, byte 5 set on a line message by a console that has not heard
 * the other's lines yet, which asks for an answer. Every message goes to
 * the other end (RETRO_LINK_BROADCAST).
 *
 * The link clock counts system clocks, 33868800 a second, whatever the
 * processor's overclock. The frontend's frame edges must be a fixed span
 * apart: the span is the console's field, 33868800 / 59.826 system clocks
 * (NTSC) or 33868800 / 49.761 (PAL), and a frame's link time stops at it,
 * should that frame be longer (the first after power-on, an interlaced
 * field's extra line), or skips its end, should it be shorter, by a few
 * clocks of the GPU's to the processor's. Messages land at their tick, never when they arrive, and the
 * processor never runs past the bus's grant except to finish what it is
 * doing, so where a byte lands depends on emulated time alone */

#include <stdint.h>
#include <string.h>

#include <boolean.h>
#include <libretro.h>

#include "../mednafen-types.h"
#include "../state.h"
#include "../state_helpers.h"

#include "psx_events.h"
#include "irq.h"
#include "sio.h"

#define SIO_CLOCK            33868800u

/* The console's field in system clocks: SIO_CLOCK / 59.826 and / 49.761 */
#define SIO_FIELD_NTSC       566122u
#define SIO_FIELD_PAL        680629u

#define SIO_STAT_TX_READY    0x0001u /* the holding register takes a byte */
#define SIO_STAT_RX_READY    0x0002u /* the receive FIFO holds a byte */
#define SIO_STAT_TX_IDLE     0x0004u /* nothing left to send */
#define SIO_STAT_RX_OVERRUN  0x0010u
#define SIO_STAT_DSR         0x0080u
#define SIO_STAT_CTS         0x0100u
#define SIO_STAT_IRQ         0x0200u

#define SIO_CTRL_TX_EN       0x0001u
#define SIO_CTRL_DTR         0x0002u
#define SIO_CTRL_RX_EN       0x0004u
#define SIO_CTRL_ACK         0x0010u
#define SIO_CTRL_RTS         0x0020u
#define SIO_CTRL_RESET       0x0040u
#define SIO_CTRL_RX_IRQ_MODE 0x0300u
#define SIO_CTRL_TX_IRQ_EN   0x0400u
#define SIO_CTRL_RX_IRQ_EN   0x0800u
#define SIO_CTRL_DSR_IRQ_EN  0x1000u

#define SIO_RX_FIFO_SIZE     8u

/* psx-sio payloads */
#define SIO_MSG_SIZE         8u
#define SIO_MSG_BYTE         1u
#define SIO_MSG_LINES        2u
#define SIO_LINE_DTR         1u
#define SIO_LINE_RTS         2u

/* A cable has two ends */
#define SIO_LINK_MAX_PORTS   2u

/* Messages taken off the bus, waiting for their tick. A full queue leaves
 * the rest on the bus, which keeps them, so nothing is lost */
#define SIO_PENDING_MAX      256u

/* How far ahead the console promises to send nothing, which is how far
 * the other console may run ahead of it, in link ticks: far while the
 * port is unused, nearer while it is set up but quiet, and half a byte
 * while bytes are moving, so a byte is stamped at the tick it arrives */
#define SIO_HORIZON_IDLE     (SIO_CLOCK / 500u)
#define SIO_HORIZON_LULL     (SIO_CLOCK / 2000u)
#define SIO_HORIZON_MIN      256u
#define SIO_HORIZON_MAX      (SIO_CLOCK / 1000u)

#define SIO_TICK_NONE        (~(uint64_t)0)

/* The port's registers and what it is doing */
static struct
{
   uint64_t tx_end;        /* link tick the byte being sent is out */
   uint64_t last_active;   /* link tick of the port's last byte */
   uint16_t mode;
   uint16_t ctrl;
   uint16_t baud;
   uint8_t  rx_fifo[SIO_RX_FIFO_SIZE];
   uint8_t  rx_head;
   uint8_t  rx_count;
   uint8_t  tx_hold;
   uint8_t  tx_hold_full;
   uint8_t  tx_committed;  /* TXEN was set with the byte held */
   uint8_t  tx_active;
   uint8_t  ever_active;
   uint8_t  overrun;
   uint8_t  irq;
   uint8_t  dsr;           /* the other end's DTR */
   uint8_t  cts;           /* the other end's RTS */
} sio_port;

/* The cable's end: what the console has promised and taken off the bus.
 * All of it is in the save state but the frontend's live objects below */
static struct
{
   uint64_t base;          /* link tick at the start of this frame */
   uint64_t span;          /* the frame's span in link ticks, 0 unknown */
   uint64_t safe;          /* the promise published */
   uint64_t granted;       /* the latest grant, SIO_TICK_NONE unbounded */
   uint64_t last_stamp;
   uint64_t next_seq;
   uint32_t last_byte_ticks;
   uint32_t peer_count;
   int32_t  self_index;
   uint32_t pending_count;
   uint8_t  lines;         /* SIO_LINE_* sent */
   uint8_t  lines_published;
   uint8_t  peer_lines;
   uint8_t  peer_lines_seen;
   uint64_t pending_tick[SIO_PENDING_MAX];
   uint64_t pending_seq[SIO_PENDING_MAX];
   uint8_t  pending_kind[SIO_PENDING_MAX];
   uint8_t  pending_value[SIO_PENDING_MAX];
   uint8_t  pending_want[SIO_PENDING_MAX];
} sio_link;

static struct retro_link_interface sio_link_iface;
static retro_link_port_t *sio_link_handle;
static bool sio_link_have_iface;
static bool sio_link_in_frame;

static const struct retro_link_port_info sio_link_port_info = {
   0, RETRO_LINK_PROTOCOL_PSX_SIO, "Serial port (link cable)",
   SIO_CLOCK, SIO_LINK_MAX_PORTS, 0, 0
};

static const struct retro_link_port_info *const sio_link_port_list[] = {
   &sio_link_port_info, NULL
};

/* ---- time ---------------------------------------------------------- */

/* System clocks the frame has run by processor timestamp ts */
static uint64_t sio_device_clocks(int32_t ts)
{
   if (ts <= 0)
      return 0;
   if (psx_overclock_factor)
      return ((uint64_t)ts << OVERCLOCK_SHIFT)
         / (uint32_t)psx_overclock_factor;
   return (uint64_t)ts;
}

static uint64_t sio_now(int32_t ts)
{
   uint64_t d = sio_device_clocks(ts);
   if (sio_link.span && d > sio_link.span)
      d = sio_link.span;
   return sio_link.base + d;
}

/* The processor timestamp at which the link reaches tick, this frame */
static int32_t sio_timestamp_of(uint64_t tick)
{
   uint64_t d;
   int64_t  ts;

   if (tick <= sio_link.base)
      return 0;
   d = tick - sio_link.base;
   if ((sio_link.span && d > sio_link.span) || d >= PSX_EVENT_MAXTS)
      return PSX_EVENT_MAXTS;
   ts = overclock_device_to_cpu_wide((int32_t)d);
   return ts >= PSX_EVENT_MAXTS ? PSX_EVENT_MAXTS : (int32_t)ts;
}

static uint32_t sio_clocks_per_byte(void)
{
   static const uint8_t factor[4] = { 1, 1, 16, 64 };
   uint32_t per_bit = (uint32_t)sio_port.baud * factor[sio_port.mode & 3];
   uint32_t bits    = 1 + 5 + ((sio_port.mode >> 2) & 3);

   if (per_bit < 8)
      per_bit = 8;
   if (sio_port.mode & 0x10)
      bits++;                                         /* parity */
   bits += ((sio_port.mode >> 6) & 3) == 3 ? 2 : 1;   /* stop */
   return per_bit * bits;
}

static uint64_t sio_horizon(uint64_t now)
{
   uint32_t per_byte, h;

   if (!sio_port.ctrl && !sio_port.tx_active && !sio_port.tx_hold_full
         && !sio_port.rx_count)
      return SIO_HORIZON_IDLE;
   per_byte = sio_clocks_per_byte();
   if (!sio_port.tx_active && !sio_port.tx_hold_full && !sio_port.rx_count
         && (!sio_port.ever_active
            || now - sio_port.last_active >= (uint64_t)per_byte * 16))
      return SIO_HORIZON_LULL;
   h = per_byte / 2;
   if (h < SIO_HORIZON_MIN)
      h = SIO_HORIZON_MIN;
   if (h > per_byte)
      h = per_byte;
   if (h > SIO_HORIZON_MAX)
      h = SIO_HORIZON_MAX;
   return h;
}

/* ---- the bus ------------------------------------------------------- */

static bool sio_link_live(void)
{
   return sio_link_handle && sio_link_in_frame;
}

static void sio_link_send(uint64_t tick, uint8_t kind, uint8_t value,
      uint8_t want)
{
   uint8_t msg[SIO_MSG_SIZE];

   if (!sio_link_live())
      return;
   if (tick < sio_link.safe)
      tick = sio_link.safe;
   if (tick < sio_link.last_stamp)
      tick = sio_link.last_stamp;
   sio_link.last_stamp = tick;

   memset(msg, 0, sizeof(msg));
   msg[0] = kind;
   msg[1] = (uint8_t)sio_link.self_index;
   msg[4] = value;
   msg[5] = want;
   sio_link_iface.send_msg(sio_link_handle, tick, RETRO_LINK_BROADCAST,
         msg, sizeof(msg));
}

static void sio_link_publish_lines(uint64_t now)
{
   if (!sio_link_live())
   {
      sio_link.lines_published = 0;
      return;
   }
   sio_link.lines_published = 1;
   sio_link_send(now, SIO_MSG_LINES, sio_link.lines,
         (uint8_t)!sio_link.peer_lines_seen);
}

static void sio_set_irq(void)
{
   if (!sio_port.irq)
   {
      sio_port.irq = 1;
      IRQ_Assert(IRQ_SIO1, true);
   }
}

static void sio_set_peer_lines(uint8_t lines)
{
   uint8_t rising = (lines & SIO_LINE_DTR) && !sio_port.dsr;

   /* crossed: the other end's DTR is DSR here, its RTS CTS */
   sio_port.dsr = (lines & SIO_LINE_DTR) ? 1 : 0;
   sio_port.cts = (lines & SIO_LINE_RTS) ? 1 : 0;
   if (rising && (sio_port.ctrl & SIO_CTRL_DSR_IRQ_EN))
      sio_set_irq();
}

static void sio_link_forget_peer(void)
{
   sio_link.peer_lines      = 0;
   sio_link.peer_lines_seen = 0;
   sio_link.lines_published = 0;
   sio_set_peer_lines(0);
}

static void sio_link_refresh_peers(void)
{
   uint32_t was   = sio_link.peer_count;
   unsigned count = 0;
   int index      = sio_link_iface.peers(sio_link_handle, &count);

   if (index < 0 || count > SIO_LINK_MAX_PORTS)
   {
      sio_link.self_index = 0;
      sio_link.peer_count = 0;
   }
   else
   {
      sio_link.self_index = index;
      sio_link.peer_count = count;
   }
   if (sio_link.peer_count == was)
      return;
   /* a cable seated or pulled: what either end heard is from another
    * bus, and with no other end nothing is on the wire */
   if (sio_link.peer_count < 2)
      sio_link.pending_count = 0;
   sio_link_forget_peer();
}

static void sio_link_drain(void)
{
   uint8_t  msg[SIO_MSG_SIZE];
   uint64_t tick;
   unsigned from;
   size_t   len;

   while (sio_link.pending_count < SIO_PENDING_MAX)
   {
      uint32_t i;

      len = sizeof(msg);
      if (!sio_link_iface.recv_msg(sio_link_handle, &tick, &from, msg, &len))
      {
         if (!len)
            break;
         /* longer than any psx-sio message: not one */
         sio_link_iface.recv_msg(sio_link_handle, NULL, NULL, NULL, NULL);
         continue;
      }
      if (len != SIO_MSG_SIZE
            || (msg[0] != SIO_MSG_BYTE && msg[0] != SIO_MSG_LINES))
         continue;
      i = sio_link.pending_count++;
      sio_link.pending_tick[i]  = tick;
      sio_link.pending_seq[i]   = sio_link.next_seq++;
      sio_link.pending_kind[i]  = msg[0];
      sio_link.pending_value[i] = msg[4];
      sio_link.pending_want[i]  = msg[5];
   }
}

static void sio_link_after_advance(uint64_t grant, uint32_t wake)
{
   if (wake & RETRO_LINK_WAKE_DETACHED)
      grant = RETRO_LINK_UNBOUNDED;
   sio_link.granted = grant == RETRO_LINK_UNBOUNDED ? SIO_TICK_NONE : grant;
   if (wake & RETRO_LINK_WAKE_TOPOLOGY)
      sio_link_refresh_peers();
   sio_link_drain();
}

static uint64_t sio_link_frame_end_tick(void)
{
   return sio_link.span ? sio_link.base + sio_link.span : SIO_TICK_NONE;
}

/* Publishes where the console stands and its promise, and runs on as
 * far as the bus lets it */
static void sio_link_rendezvous(uint64_t now)
{
   uint64_t frame_end = sio_link_frame_end_tick();
   uint64_t request, grant;
   uint32_t wake      = RETRO_LINK_WAKE_NONE;

   if (now + sio_horizon(now) > sio_link.safe)
      sio_link.safe = now + sio_horizon(now);
   /* a console that finished an instruction past its grant counts as
    * having stopped there */
   if (sio_link.granted != SIO_TICK_NONE && now > sio_link.granted)
      now = sio_link.granted;
   request = sio_link.safe;
   if (request > frame_end)
      request = frame_end;
   if (request < now)
      request = now;
   grant = sio_link_iface.advance(sio_link_handle, now, sio_link.safe,
         request, &wake);
   sio_link_after_advance(grant, wake);
   if (sio_link.peer_count >= 2
         && (!sio_link.peer_lines_seen || !sio_link.lines_published))
      sio_link_publish_lines(now);
}

/* The console stops at its grant to ask for more, unless nothing bounds
 * it or the grant reaches the end of its frame */
static bool sio_link_needs_rendezvous(void)
{
   return sio_link_live() && sio_link.granted != SIO_TICK_NONE
      && sio_link.granted < sio_link_frame_end_tick();
}

/* ---- the port ------------------------------------------------------ */

static void sio_tx_kick(uint64_t at)
{
   uint32_t per_byte;
   uint64_t land;

   if (sio_port.tx_active || !sio_port.tx_hold_full
         || !sio_port.tx_committed)
      return;
   per_byte                 = sio_clocks_per_byte();
   sio_port.tx_hold_full    = 0;
   sio_port.tx_committed    = 0;
   sio_port.tx_active       = 1;
   sio_port.tx_end          = at + per_byte;
   sio_port.last_active     = at;
   sio_port.ever_active     = 1;

   /* stamped when it has arrived whole at the other end, and never
    * nearer the byte before than that byte took */
   land = sio_port.tx_end;
   if (sio_link.last_byte_ticks
         && land < sio_link.last_stamp + sio_link.last_byte_ticks)
      land = sio_link.last_stamp + sio_link.last_byte_ticks;
   sio_link.last_byte_ticks = per_byte;
   sio_link_send(land, SIO_MSG_BYTE, sio_port.tx_hold, 0);
}

static void sio_tx_done(void)
{
   uint64_t at        = sio_port.tx_end;
   sio_port.tx_active = 0;
   if (sio_port.ctrl & SIO_CTRL_TX_IRQ_EN)
      sio_set_irq();
   sio_tx_kick(at);
}

static void sio_rx(uint8_t value, uint64_t at)
{
   if (!(sio_port.ctrl & SIO_CTRL_RX_EN))
      return;
   if (sio_port.rx_count >= SIO_RX_FIFO_SIZE)
   {
      sio_port.overrun = 1;
      return;
   }
   sio_port.rx_fifo[(sio_port.rx_head + sio_port.rx_count)
      & (SIO_RX_FIFO_SIZE - 1)] = value;
   sio_port.rx_count++;
   sio_port.last_active = at;
   sio_port.ever_active = 1;
   if ((sio_port.ctrl & SIO_CTRL_RX_IRQ_EN) && sio_port.rx_count
         >= (1u << ((sio_port.ctrl & SIO_CTRL_RX_IRQ_MODE) >> 8)))
      sio_set_irq();
}

static void sio_apply(uint32_t i)
{
   uint64_t tick  = sio_link.pending_tick[i];
   uint8_t  kind  = sio_link.pending_kind[i];
   uint8_t  value = sio_link.pending_value[i];
   uint8_t  want  = sio_link.pending_want[i];
   uint32_t last  = --sio_link.pending_count;

   sio_link.pending_tick[i]  = sio_link.pending_tick[last];
   sio_link.pending_seq[i]   = sio_link.pending_seq[last];
   sio_link.pending_kind[i]  = sio_link.pending_kind[last];
   sio_link.pending_value[i] = sio_link.pending_value[last];
   sio_link.pending_want[i]  = sio_link.pending_want[last];

   if (kind == SIO_MSG_BYTE)
      sio_rx(value, tick);
   else
   {
      /* answer an end not heard before, or one that has not heard this
       * one: each asks only while deaf, so a pair settles at once */
      bool answer = !sio_link.peer_lines_seen || want;
      sio_link.peer_lines      = value;
      sio_link.peer_lines_seen = 1;
      sio_set_peer_lines(value);
      if (answer)
         sio_link_publish_lines(tick);
   }
}

/* The earliest message that has landed by limit, or SIO_PENDING_MAX */
static uint32_t sio_next_landed(uint64_t limit)
{
   uint32_t i, best = SIO_PENDING_MAX;

   for (i = 0; i < sio_link.pending_count; i++)
   {
      if (sio_link.pending_tick[i] > limit)
         continue;
      if (best == SIO_PENDING_MAX
            || sio_link.pending_tick[i] < sio_link.pending_tick[best]
            || (sio_link.pending_tick[i] == sio_link.pending_tick[best]
               && sio_link.pending_seq[i] < sio_link.pending_seq[best]))
         best = i;
   }
   return best;
}

/* What has happened by now, in order: bytes sent out, messages landed */
static void sio_catch_up(uint64_t now)
{
   uint64_t limit = now;

   if (sio_link.granted != SIO_TICK_NONE && limit > sio_link.granted)
      limit = sio_link.granted;
   for (;;)
   {
      uint32_t landed = sio_next_landed(limit);

      if (sio_port.tx_active && sio_port.tx_end <= now
            && (landed == SIO_PENDING_MAX
               || sio_port.tx_end <= sio_link.pending_tick[landed]))
         sio_tx_done();
      else if (landed != SIO_PENDING_MAX)
         sio_apply(landed);
      else
         break;
   }
}

static int32_t sio_next_event(int32_t timestamp)
{
   uint64_t tick = SIO_TICK_NONE;
   uint32_t i;
   int32_t  ts;

   if (sio_port.tx_active)
      tick = sio_port.tx_end;
   for (i = 0; i < sio_link.pending_count; i++)
      if (sio_link.pending_tick[i] < tick)
         tick = sio_link.pending_tick[i];
   if (sio_link_needs_rendezvous() && sio_link.granted < tick)
      tick = sio_link.granted;
   if (tick == SIO_TICK_NONE)
      return PSX_EVENT_MAXTS;
   ts = sio_timestamp_of(tick);
   return ts > timestamp ? ts : timestamp + 1;
}

int32_t SIO_Update(int32_t timestamp)
{
   uint64_t now = sio_now(timestamp);

   sio_catch_up(now);
   if (sio_link_needs_rendezvous() && now >= sio_link.granted)
   {
      sio_link_rendezvous(now);
      sio_catch_up(now);
   }
   return sio_next_event(timestamp);
}

static void sio_port_reset(void)
{
   uint8_t dsr = sio_port.dsr, cts = sio_port.cts;

   if (sio_port.irq)
      IRQ_Assert(IRQ_SIO1, false);
   memset(&sio_port, 0, sizeof(sio_port));
   /* the other end's lines are its own */
   sio_port.dsr = dsr;
   sio_port.cts = cts;
}

static void sio_set_lines(uint64_t now)
{
   uint8_t was    = sio_link.lines;
   sio_link.lines = (uint8_t)(((sio_port.ctrl & SIO_CTRL_DTR) ? SIO_LINE_DTR : 0)
      | ((sio_port.ctrl & SIO_CTRL_RTS) ? SIO_LINE_RTS : 0));
   if (sio_link.lines != was || !sio_link.lines_published)
      sio_link_publish_lines(now);
}

void SIO_Power(void)
{
   sio_port_reset();
   sio_port.dsr = sio_link.peer_lines & SIO_LINE_DTR ? 1 : 0;
   sio_port.cts = sio_link.peer_lines & SIO_LINE_RTS ? 1 : 0;
   /* the lines drop, which the other end hears at the next frame */
   if (sio_link.lines)
      sio_link.lines_published = 0;
   sio_link.lines = 0;
}

uint32_t SIO_Read(int32_t timestamp, uint32_t A)
{
   uint32_t ret = 0;

   sio_catch_up(sio_now(timestamp));

   switch(A & 0xE)
   {
      case 0x0:
         ret = 0xFF;
         if (sio_port.rx_count)
         {
            ret = sio_port.rx_fifo[sio_port.rx_head];
            sio_port.rx_head = (sio_port.rx_head + 1) & (SIO_RX_FIFO_SIZE - 1);
            sio_port.rx_count--;
         }
         break;
      case 0x4:
         if (!sio_port.tx_hold_full)
            ret |= SIO_STAT_TX_READY;
         if (sio_port.rx_count)
            ret |= SIO_STAT_RX_READY;
         if (!sio_port.tx_hold_full && !sio_port.tx_active)
            ret |= SIO_STAT_TX_IDLE;
         if (sio_port.overrun)
            ret |= SIO_STAT_RX_OVERRUN;
         if (sio_port.dsr)
            ret |= SIO_STAT_DSR;
         if (sio_port.cts)
            ret |= SIO_STAT_CTS;
         if (sio_port.irq)
            ret |= SIO_STAT_IRQ;
         break;
      case 0x8:
         ret = sio_port.mode;
         break;
      case 0xA:
         ret = sio_port.ctrl;
         break;
      case 0xE:
         ret = sio_port.baud;
         break;
      default:
         break;
   }

   PSX_SetEventNT(PSX_EVENT_SIO, sio_next_event(timestamp));
   return (ret >> ((A & 1) * 8));
}

void SIO_Write(int32_t timestamp, uint32_t A, uint32_t V)
{
   uint64_t now = sio_now(timestamp);

   sio_catch_up(now);
   V <<= (A & 1) * 8;

   switch(A & 0xE)
   {
      case 0x0:
         sio_port.tx_hold      = (uint8_t)V;
         sio_port.tx_hold_full = 1;
         if (sio_port.ctrl & SIO_CTRL_TX_EN)
            sio_port.tx_committed = 1;
         sio_tx_kick(now);
         break;
      case 0x8:
         sio_port.mode = (uint8_t)V;   /* (there is no more of it) */
         break;
      case 0xA:
         if (V & SIO_CTRL_RESET)
         {
            sio_port_reset();
            sio_set_lines(now);
            break;
         }
         if ((V & SIO_CTRL_ACK) && (sio_port.irq || sio_port.overrun))
         {
            sio_port.overrun = 0;
            if (sio_port.irq)
            {
               sio_port.irq = 0;
               IRQ_Assert(IRQ_SIO1, false);
            }
         }
         sio_port.ctrl = (uint16_t)(V & ~(SIO_CTRL_ACK | SIO_CTRL_RESET));
         sio_set_lines(now);
         if (sio_port.ctrl & SIO_CTRL_TX_EN)
            sio_port.tx_committed = sio_port.tx_hold_full;
         sio_tx_kick(now);
         break;
      case 0xE:
         sio_port.baud = (uint16_t)V;
         break;
      default:
         break;
   }

   PSX_SetEventNT(PSX_EVENT_SIO, sio_next_event(timestamp));
}

/* ---- the cable ----------------------------------------------------- */

/* A console's cable end as it is at power-on, for each game loaded: the
 * link clock starts at 0, unbounded, nothing heard */
static void sio_link_clear(void)
{
   memset(&sio_link, 0, sizeof(sio_link));
   sio_link.granted = SIO_TICK_NONE;
   sio_port.dsr     = 0;
   sio_port.cts     = 0;
}

bool sio_link_init(retro_environment_t environ_cb)
{
   sio_link_clear();
   memset(&sio_link_iface, 0, sizeof(sio_link_iface));
   sio_link_iface.interface_version = RETRO_LINK_INTERFACE_VERSION;
   sio_link_iface.ports             = sio_link_port_list;
   sio_link_have_iface = environ_cb
      && environ_cb(RETRO_ENVIRONMENT_GET_LINK_INTERFACE, &sio_link_iface);
   return sio_link_have_iface;
}

void sio_link_attach(bool pal)
{
   if (!sio_link_have_iface || sio_link_handle)
      return;
   sio_link_handle = sio_link_iface.attach(0, RETRO_LINK_PROTOCOL_PSX_SIO,
         SIO_CLOCK);
   sio_link.span            = sio_link_handle
      ? (pal ? SIO_FIELD_PAL : SIO_FIELD_NTSC) : 0;
   sio_link.granted         = SIO_TICK_NONE;
   sio_link.peer_count      = 0;
   sio_link.self_index      = 0;
   sio_link.pending_count   = 0;
   sio_link.lines_published = 0;
   sio_link_forget_peer();
}

void sio_link_detach(void)
{
   if (sio_link_handle)
      sio_link_iface.detach(sio_link_handle);
   sio_link_handle   = NULL;
   sio_link_in_frame = false;
   sio_link_clear();
}

void sio_link_frame_begin(void)
{
   sio_link_in_frame = true;
   if (sio_link_handle)
   {
      /* the frame-start advance, before anything runs */
      sio_link_rendezvous(sio_link.base);
      /* what landed in the end of the last frame that it skipped */
      sio_catch_up(sio_link.base);
   }
   PSX_SetEventNT(PSX_EVENT_SIO, sio_next_event(0));
}

void sio_link_frame_end(int32_t timestamp)
{
   uint64_t clocks = sio_device_clocks(timestamp);

   if (sio_link_handle && sio_link_in_frame)
   {
      uint64_t frame_end = sio_link.base + sio_link.span;
      uint64_t now       = sio_now(timestamp);
      uint64_t grant;
      uint32_t wake;

      if (sio_link.granted != SIO_TICK_NONE && now > sio_link.granted)
         now = sio_link.granted;

      /* where the frame was shorter than its span, the bus is asked for
       * the rest of it: what lands there is taken at the next frame's
       * start */
      if (sio_link.granted != SIO_TICK_NONE && sio_link.granted < frame_end)
      {
         if (frame_end > sio_link.safe)
            sio_link.safe = frame_end;
         wake  = RETRO_LINK_WAKE_NONE;
         grant = sio_link_iface.advance(sio_link_handle, now,
               sio_link.safe, frame_end, &wake);
         sio_link_after_advance(grant, wake);
      }

      /* the frame-end publish, promising a little of the next frame */
      if (frame_end + sio_horizon(frame_end) > sio_link.safe)
         sio_link.safe = frame_end + sio_horizon(frame_end);
      wake  = RETRO_LINK_WAKE_NONE;
      grant = sio_link_iface.advance(sio_link_handle, frame_end,
            sio_link.safe, frame_end, &wake);
      sio_link_after_advance(grant, wake);

      sio_link.base = frame_end;
   }
   else if (sio_link.span)
      sio_link.base += sio_link.span;
   else
      sio_link.base += clocks;
   sio_link_in_frame = false;
}

int SIO_StateAction(void *data, int load, int data_only)
{
   static SFORMAT StateRegs[] =
   {
      SFVARN(sio_port.tx_end, "TxEnd"),
      SFVARN(sio_port.last_active, "LastActive"),
      SFVARN(sio_port.mode, "Mode"),
      SFVARN(sio_port.ctrl, "Control"),
      SFVARN(sio_port.baud, "BaudRate"),
      SFARRAYN(sio_port.rx_fifo, SIO_RX_FIFO_SIZE, "RxFifo"),
      SFVARN(sio_port.rx_head, "RxHead"),
      SFVARN(sio_port.rx_count, "RxCount"),
      SFVARN(sio_port.tx_hold, "TxHold"),
      SFVARN(sio_port.tx_hold_full, "TxHoldFull"),
      SFVARN(sio_port.tx_committed, "TxCommitted"),
      SFVARN(sio_port.tx_active, "TxActive"),
      SFVARN(sio_port.ever_active, "EverActive"),
      SFVARN(sio_port.overrun, "Overrun"),
      SFVARN(sio_port.irq, "Irq"),
      SFVARN(sio_port.dsr, "Dsr"),
      SFVARN(sio_port.cts, "Cts"),

      SFVARN(sio_link.base, "LinkBase"),
      SFVARN(sio_link.span, "LinkSpan"),
      SFVARN(sio_link.safe, "LinkSafe"),
      SFVARN(sio_link.granted, "LinkGranted"),
      SFVARN(sio_link.last_stamp, "LinkLastStamp"),
      SFVARN(sio_link.next_seq, "LinkNextSeq"),
      SFVARN(sio_link.last_byte_ticks, "LinkLastByte"),
      SFVARN(sio_link.peer_count, "LinkPeers"),
      SFVARN(sio_link.self_index, "LinkSelf"),
      SFVARN(sio_link.pending_count, "LinkPendingCount"),
      SFVARN(sio_link.lines, "LinkLines"),
      SFVARN(sio_link.lines_published, "LinkLinesPublished"),
      SFVARN(sio_link.peer_lines, "LinkPeerLines"),
      SFVARN(sio_link.peer_lines_seen, "LinkPeerLinesSeen"),
      SFARRAY64N(sio_link.pending_tick, SIO_PENDING_MAX, "LinkPendingTick"),
      SFARRAY64N(sio_link.pending_seq, SIO_PENDING_MAX, "LinkPendingSeq"),
      SFARRAYN(sio_link.pending_kind, SIO_PENDING_MAX, "LinkPendingKind"),
      SFARRAYN(sio_link.pending_value, SIO_PENDING_MAX, "LinkPendingValue"),
      SFARRAYN(sio_link.pending_want, SIO_PENDING_MAX, "LinkPendingWant"),

      SFEND
   };
   int ret = MDFNSS_StateAction(data, load, data_only, StateRegs, "SIO");

   if (load)
   {
      if (sio_link.pending_count > SIO_PENDING_MAX)
         sio_link.pending_count = SIO_PENDING_MAX;
      sio_port.rx_head &= SIO_RX_FIFO_SIZE - 1;
      if (sio_port.rx_count > SIO_RX_FIFO_SIZE)
         sio_port.rx_count = SIO_RX_FIFO_SIZE;
      /* a state saved with no cable in, or before this port was emulated,
       * leaves the link's grant unbounded: the next frame asks again */
      if (!sio_link_handle)
         sio_link.granted = SIO_TICK_NONE;
   }

   return(ret);
}
