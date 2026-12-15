/* What the builders of pictures between the game's own share. Every
 * value is a u32 of the caller's.
 *
 * The core's presents against the console's fields, with Stock Time: P
 * presents in F fields, present i (counted from the one field 0 begins
 * at) beginning i * F / P fields in. A present that begins before a
 * field shows the picture the display had when it began, whole, so a
 * flip at a field is seen from the first present that begins at or after
 * it.
 *
 * FF_PRESENT_IN: the present a field begins inside (the one being made
 *   at its start), counted from field 0's; the present port's count less
 *   this, the least seen, is the count of field 0's
 * FF_PRESENT_AT: the first present that begins at or after a field: the
 *   one a flip at that field is seen from
 * FF_PRESENTS_AFTER: the presents a flip at a field is on show for, the
 *   next one coming as many fields later as this one did after the one
 *   before: the slots after the flip are 1 .. this less one
 *
 * FF_RATE: the rate a present base was found at, never 0
 * FF_BASE_STANDS: a present base kept stands against one found now: it
 *   is the least (present - FF_PRESENT_IN) seen at this rate; one found
 *   at another (a setting changed, a state saved at another) is found
 *   again, as it can be greater
 *
 * FF_SLOT: the picture slot (0..7) for the picture k presents after a
 *   flip: the present's own, so a slot comes round again eight presents
 *   later, after its picture has been scanned, however soon after the
 *   flip the next tick's builder runs (a picture between can be on show
 *   into the next field, at three presents in two)
 *
 * FF_POINTER: a word that addresses the console's RAM or scratchpad. A
 *   word of memory made part of the way between two ticks' is the tick's
 *   where either is one: part of the way between two addresses can be
 *   one the console cannot load a word from */
#ifndef FF_BETWEEN_H
#define FF_BETWEEN_H

#define FF_PRESENT_IN(field, np, nf) ((u32)(field) * (np) / (nf))
#define FF_PRESENT_AT(field, np, nf) \
   (((u32)(field) * (np) + (nf) - 1) / (nf))

#define FF_PRESENTS_AFTER(field, fields, np, nf) \
   (FF_PRESENT_AT((u32)(field) + (u32)(fields), np, nf) \
    - FF_PRESENT_AT(field, np, nf))

#define FF_RATE(np, nf) (0x100u | (u32)(np) | (u32)(nf) << 4)

#define FF_BASE_STANDS(known, kept, base, np, nf) \
   ((known) == FF_RATE(np, nf) \
    && (s32)((((u32)(base)) - ((u32)(kept))) << 8) >= 0)

#define FF_SLOT(flip, k) (((u32)(flip) + (u32)(k)) & 7u)

#define FF_POINTER(w) \
   ((((u32)(w)) & 0xdf800000u) == 0x80000000u \
    || (((u32)(w)) & 0xfffffc00u) == 0x1f800000u)

#endif
