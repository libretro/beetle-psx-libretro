/* The GPU's update (gpu.c), made twice: GPU_UpdateInt, the console's own,
 * and GPU_UpdateIntStock, the one a disc with patches runs, which keeps
 * the console's own time beside the scan's when a patch asks for it
 * (gpu_stock). gpu.c defines GPU_UPDATE_NAME and GPU_UPDATE_STOCK before
 * each inclusion. */

static int32_t GPU_UPDATE_NAME(const int32_t sys_timestamp, int mode)
{
   int32_t next_dt;
   int32_t part_dt;           /* to the end of the line's part */
   bool    regular = true;    /* the events are EventCycles apart up to it */
   int32_t gpu_clocks;
   bool    quiet;
   const uint32_t dmc = (GPU.DisplayMode & 0x40) ? 4 : (GPU.DisplayMode & 0x3);
   const uint32_t dmw = gpu_dot_line[dmc];   /* Must be <= 768 */
   int32_t sys_clocks = sys_timestamp - GPU.lastts;

   if (GPU_UPDATE_STOCK && gpu_stock.on && GPU.idle_virtual)
      gpu_stock_sync_left();

   /* (nothing to do: but the console's side may be behind the scan's,
    * and something that brings the GPU up to date is asking) */
   if(!sys_clocks && !(GPU_UPDATE_STOCK && gpu_stock.on && gpu_stock.pend
            && mode != GPU_UPD_EVENT))
      goto TheEnd;

   if (GPU_UPDATE_STOCK && gpu_stock.on)
   {
      /* The scan's own line ends are events the console does not have:
       * what the program sees of the GPU - the console's lines, the
       * drawing time and the commands waiting for it - moves only at
       * the console's own events, and where something else brings the
       * GPU up to date, as it does there */
      gpu_stock.pend += sys_clocks;
      gpu_stock.left -= sys_clocks;
      if (mode != GPU_UPD_EVENT || gpu_stock.left <= 0)
      {
         const int32_t pend = gpu_stock.pend;
         gpu_stock.pend = 0;
         gpu_stock_advance(sys_timestamp, pend);

         GPU.DrawTimeAvail += pend << (1 + psx_gpu_overclock_shift);

         if(GPU.DrawTimeAvail > (2*EventCycles << psx_gpu_overclock_shift))
            GPU.DrawTimeAvail = (2*EventCycles << psx_gpu_overclock_shift);

         if(GPU_BlitterFIFO.in_count && GPU.InCmd != INCMD_FBREAD)
            ProcessFIFO(GPU_BlitterFIFO.in_count);
      }
   }
   else
   {
      GPU.DrawTimeAvail += sys_clocks << (1 + psx_gpu_overclock_shift);

      if(GPU.DrawTimeAvail > (2*EventCycles << psx_gpu_overclock_shift))
         GPU.DrawTimeAvail = (2*EventCycles << psx_gpu_overclock_shift);

      if(GPU_BlitterFIFO.in_count && GPU.InCmd != INCMD_FBREAD)
         ProcessFIFO(GPU_BlitterFIFO.in_count);
   }

   /*puts("GPU Update Start"); */

   GPU.GPUClockCounter += (uint64_t)sys_clocks * GPU.GPUClockRatio;

   gpu_clocks       = GPU.GPUClockCounter >> 16;
   GPU.GPUClockCounter -= gpu_clocks << 16;

   while(gpu_clocks > 0)
   {
      int32_t chunk_clocks = gpu_clocks;
      int32_t dot_clocks;

      if(chunk_clocks > GPU.LineClockCounter)
         chunk_clocks = GPU.LineClockCounter;
      if(TIMER_HBlankSeen() && !(GPU_UPDATE_STOCK && gpu_stock.on))
      {
         const int32_t to = gpu_to_blank_end(GPU.LinePhase,
               GPU.LineClockCounter);
         if(chunk_clocks > to)
            chunk_clocks = to;
      }

      gpu_clocks -= chunk_clocks;
      GPU.LineClockCounter -= chunk_clocks;

      GPU.DotClockCounter += chunk_clocks;
      dot_clocks = gpu_dots(GPU.DotClockCounter, dmc);
      GPU.DotClockCounter -= dot_clocks * gpu_dot_ratios[dmc];

      if (!(GPU_UPDATE_STOCK && gpu_stock.on))
         TIMER_AddDotClocks(dot_clocks);


      if(!GPU.LineClockCounter)
      {
         /* We could just call this at the top of GPU_Update(), but */
         /* do it here for slightly less CPU usage(presumably). */
         if (!(GPU_UPDATE_STOCK && gpu_stock.on) && TIMER_LineEndsSeen())
            PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));

         GPU.LinePhase = (GPU.LinePhase + 1) & 1;

         if(GPU.LinePhase)
         {
            if (!(GPU_UPDATE_STOCK && gpu_stock.on))
               TIMER_SetHRetrace(true);
            if((GPU.DisplayMode & DISP_PAL) && fast_pal) {
               GPU.LineClockCounter = (200 * 50) / 59.94;
            } else {
               GPU.LineClockCounter = 200;
            }
            if (!(GPU_UPDATE_STOCK && gpu_stock.on))
               TIMER_ClockHRetrace();
         }
         else
         {
            int32_t surf_pitch;
            int32_t line_timestamp;
            uint32_t *dest;
            unsigned pix_clock_div;
            unsigned pix_clock;
            unsigned pix_clock_offset;
            unsigned dmw_width;
            unsigned displayfb_yoffset;
            unsigned int VisibleLineCount;
            unsigned int FirstVisibleLine;
            uint32_t vert_end;
            /* The picture's lines go by the video standard it is output in.
             * An NTSC picture has 48 lines fewer than a PAL console shows,
             * and a PAL one 48 more than an NTSC console does: shown too,
             * but interlaced the frontend was not promised that many, and
             * it is the middle then. */
            const bool pal_lines = (GPU.DisplayMode & DISP_PAL) != 0;
            const bool other     = pal_lines != GPU.HardwarePALType;
            const bool middle    = other && pal_lines
               && (GPU.DisplayMode & DISP_INTERLACED);
            const int rows       = GPU.HardwarePALType
               || (other && !middle) ? 288 : 240;
            const int more       = !other || middle ? 0 : pal_lines ? 48 : -48;
            unsigned int FirstVisibleLineTemp =
               GPU.LineVisFirst + (pal_lines ? (middle ? 44 : 20) : 16);
            unsigned int VisibleLineCountTemp =
               GPU.LineVisLast + 1 - GPU.LineVisFirst + more;

            if (crop_overscan == 2)
            {
               const unsigned int count = (GPU.VertEnd - GPU.VertStart)
                  - ((GPU.HardwarePALType ? 287 : 239) - GPU.LineVisLast)
                  - GPU.LineVisFirst;
               if (count <= (unsigned int)rows)
               {
                  FirstVisibleLineTemp = GPU.LineVisFirst + GPU.VertStart;
                  VisibleLineCountTemp = count;
               }
            }
            FirstVisibleLine = FirstVisibleLineTemp;
            VisibleLineCount = VisibleLineCountTemp;

            if (!(GPU_UPDATE_STOCK && gpu_stock.on))
               TIMER_SetHRetrace(false);

            if(GPU.DisplayMode & DISP_PAL)
            {
               if (fast_pal) {
                  GPU.LineClockCounter = ((3405 - 200) * 50) / 59.94;
               } else {
                  GPU.LineClockCounter = 3405 - 200;
               }
            }
            else
               GPU.LineClockCounter = 3412 + GPU.PhaseChange - 200;

            GPU.scanline++;
            if (GPU.scanline >= GPU.LinesPerField)
               GPU.scanline %= GPU.LinesPerField;
            /* A display range that ends below the field's last line ends
             * with the field (no VBlank would ever come otherwise) */
            vert_end     = GPU.VertEnd < GPU.LinesPerField ? GPU.VertEnd : 0;
            GPU.PhaseChange = !GPU.PhaseChange;
            /* The whole dots of a line are counted, no more (nugget,
             * tests/gpu/gpustat-mirror) */
            GPU.DotClockCounter = 0;

            /* A frame ends here, unless the display goes on: then it ends
             * with the display or, at the latest, the field (below), so
             * that the last lines are this frame's too. */
            if(GPU.scanline == (pal_lines ? 308 : 256)
                  && GPU.VertEnd <= GPU.scanline)
            {
               if(GPU.sl_zero_reached)
               {
                  PSX_RequestMLExit();
                  if (GPU_UPDATE_STOCK && pm_pic.open)
                     pm_pic_frame_end();
               }
            }

            if(GPU.scanline == (GPU.LinesPerField - 1))
            {
               if(GPU.sl_zero_reached)
               {
                  PSX_RequestMLExit();
                  if (GPU_UPDATE_STOCK && pm_pic.open)
                     pm_pic_frame_end();
               }

               if(GPU.DisplayMode & DISP_INTERLACED)
                  GPU.field = !GPU.field;
               else
                  GPU.field = 0;
            }

            /* a present's scan begins: in the console's vertical blank
             * or not */
            if (GPU_UPDATE_STOCK && GPU.scanline == 0)
            {
               gpu_stock_nlines     = 0;
               gpu_stock_line_blank = gpu_stock.on && gpu_stock.in_vblank;
               gpu_stock_latched    = false;
               gpu_stock_snap_rows  = 0;
            }

            /* (mostly the update is at the line's end itself) */
            line_timestamp = sys_timestamp;
            if(gpu_clocks)
               line_timestamp = sys_timestamp
                  - ((uint64_t)gpu_clocks * 65536) / GPU.GPUClockRatio;

            if(GPU.scanline == 0)
            {
               assert(GPU.sl_zero_reached == false);
               GPU.sl_zero_reached = true;
               /* the lines of a present a patch may have a picture for */
               if (GPU_UPDATE_STOCK && pm_pic.used)
               {
                  pm_pic.open   = true;
                  pm_pic.nlines = 0;
               }

               if(GPU.DisplayMode & DISP_INTERLACED)
               {
                  if(GPU.DisplayMode & DISP_PAL)
                     GPU.LinesPerField = 313 - GPU.field;
                  else                   /* NTSC */
                     GPU.LinesPerField = 263 - GPU.field;
               }
               else
               {
                  GPU.field = 0;  /* May not be the correct place for this? */

                  if(GPU.DisplayMode & DISP_PAL)
                     GPU.LinesPerField = 314;
                  else        /* NTSC */
                     GPU.LinesPerField = 263;
               }


               if (rhi_intf_is_type() == RHI_SOFTWARE && GPU.espec)
               {
                  int i;
                  GPU.espec->InterlaceOn = (bool)(GPU.DisplayMode & DISP_INTERLACED);
                  GPU.espec->InterlaceField = (bool)(GPU.DisplayMode & DISP_INTERLACED) && GPU.field;

                  GPU.DisplayRect->x = 0;
                  GPU.DisplayRect->y = 0;
                  GPU.DisplayRect->w = 0;
                  GPU.DisplayRect->h = VisibleLineCount << (bool)(GPU.DisplayMode & DISP_INTERLACED);

                  /* Clear ~0 state. */
                  GPU.LineWidths[0] = 0;

                  for(i = 0; i < (GPU.DisplayRect->y + GPU.DisplayRect->h); i++)
                     GPU.LineWidths[i] = 2;
                  gpu_surface_clear(GPU.surface,
                        GPU.DisplayRect->y + GPU.DisplayRect->h, 2);

                  EnterLoan(
                           (bool)(GPU.DisplayMode & DISP_PAL) == GPU.HardwarePALType
                        && !GPU.espec->InterlaceOn
                        && GPU.DisplayRect->h == GPU.espec->loan_h);
               }
            }

            /* */
            /* Don't mess with the order of evaluation of */
            /* these scanline == VertXXX && (InVblankwhatever) if statements */
            /* and the following IRQ/timer vblank stuff */
            /* unless you know what you're doing!!! */
            /* (IE you've run further tests to refine the behavior) */
            if(GPU.scanline == vert_end && !GPU.InVBlank)
            {
               if(GPU.sl_zero_reached)
               {
                  /* Gameplay in Descent(NTSC) has vblank at scanline 236 */
                  /* */
                  /* Mikagura Shoujo Tanteidan has vblank at scanline 192 during intro */
                  /*  FMV(which we don't handle here because low-latency in that case is not so important). */
                  /* */
                  if(GPU.scanline >= (pal_lines ? 260 : 232))
                  {
                     PSX_RequestMLExit();
                     if (GPU_UPDATE_STOCK && pm_pic.open)
                        pm_pic_frame_end();
                  }
               }

               GPU.InVBlank = true;

               GPU.DisplayFB_CurYOffset = 0;

               if((GPU.DisplayMode & 0x24) == 0x24)
                  GPU.field_ram_readout = !GPU.field;
               else
                  GPU.field_ram_readout = 0;
            }

            if(GPU.scanline == GPU.VertStart && GPU.InVBlank)
            {
               GPU.InVBlank = false;

               /* Note to self: X-Men Mutant Academy */
               /* relies on this being set on the proper */
               /* scanline in 480i mode(otherwise it locks up on startup). */
               /*if(HeightMode) */
               /* DisplayFB_CurYOffset = field; */
            }

            if (!(GPU_UPDATE_STOCK && gpu_stock.on))
            {
               IRQ_Assert(IRQ_VBLANK, GPU.InVBlank);
               TIMER_SetVBlank(GPU.InVBlank);
            }

            displayfb_yoffset = GPU.DisplayFB_CurYOffset;

            /* Needs to occur even in vblank. */
            /* Not particularly confident about the timing */
            /* of this in regards to vblank and the */
            /* upper bit(ODE) of the GPU status port, though the */
            /* test that showed an oddity was pathological in */
            /* that VertEnd < VertStart in it. */
            if((GPU.DisplayMode & 0x24) == 0x24)
               displayfb_yoffset = (GPU.DisplayFB_CurYOffset << 1) + (GPU.InVBlank ? 0 : GPU.field_ram_readout);

            GPU.DisplayFB_CurLineYReadout = (GPU.DisplayFB_YStart + displayfb_yoffset) & 0x1FF;

            dmw_width = 0;
            pix_clock_offset = 0;
            pix_clock = 0;
            pix_clock_div = 0;
            dest = NULL;

            /* Surface pitch handed to FrontIO_GPULineHook below.
             * The hook only dereferences this when its `pixels`
             * argument is non-NULL (crosshair plotting, lightgun
             * sample), and `pixels` is always NULL outside the SW
             * renderer.  Reading GPU.surface->pitch32 directly
             * would NULL-deref on the HW renderers because
             * alloc_surface skips the SW surface allocation
             * there.  The placeholder value isn't used; we just
             * need *some* defined value to pass through. */
            surf_pitch = GPU.surface ? GPU.surface->pitch32 : 0;

            /* The display/scanout output below writes renderer-visible state
             * (GPU.LineWidths, the software surface, and the HW scanout
             * records) and dereferences espec/surface. When a HW context has
             * been torn down and not yet reset, the renderer is gone and none
             * of that state may be touched until libretro signals the context
             * is ready again (rhi_intf_context_ready); driving it through the
             * down window is a use-after-free. The software renderer is always
             * ready, so native software builds are unaffected. */
            if(rhi_intf_context_ready()
                  && GPU.scanline >= FirstVisibleLine
                  && GPU.scanline < (FirstVisibleLine + VisibleLineCount))
            {
               int32_t fb_x      = GPU.DisplayFB_XStart * 2;
               int32_t dx_start, dx_end;
               /* A field's lines interleave with the other field's,
                * unless they are bobbed */
               int32_t dest_line =
                  (GPU.espec->InterlaceOn && psx_gpu_bob_scanout)
                  ? (int32_t)(GPU.scanline - FirstVisibleLine)
                  : ((GPU.scanline - FirstVisibleLine) << GPU.espec->InterlaceOn)
                     + GPU.espec->InterlaceField;

               /* One crop window for the whole frame */
               if (GPU.scanline == FirstVisibleLine)
                  GPU.crop_window = rhi_common_crop_window(crop_overscan,
                        (int32_t)GPU.HorizStart, (int32_t)GPU.HorizEnd);

               /* The dynamic crop moves the picture to the start of the
                * crop window, unless GPU.HorizStart is intentionally very
                * high: 938 fixes Gunbird (1008) and Mobile Light Force (EU
                * release of Gunbird), but this value should be lowered in
                * the future if necessary.  Additionally cut off everything
                * after GPU.HorizEnd that shouldn't be in the viewport (the
                * hardware renderers already take care of this). */
               if (crop_overscan == 2 && GPU.HorizStart < 938)
               {
                  dx_start = RHI_CROP_WIN_START(GPU.crop_window);
                  dx_end   = dx_start + GPU.HorizEnd - GPU.HorizStart;
               }
               else
               {
                  dx_start = GPU.HorizStart;
                  dx_end   = GPU.HorizEnd - (GPU.HorizStart < 938 ? 0 : 1);
               }

               if(dx_end < dx_start)
                  dx_end = dx_start;

               dx_start = gpu_dots(dx_start, dmc) - gpu_dots(488, dmc);
               dx_end   = gpu_dots(dx_end, dmc) - gpu_dots(488, dmc);

               if(dx_start < 0)
               {
                  fb_x -= dx_start * ((GPU.DisplayMode & DISP_RGB24) ? 3 : 2);
                  fb_x &= 0x7FF; /*0x3FF; */
                  dx_start = 0;
               }

               if((uint32_t)dx_end > dmw)
                  dx_end = dmw;

               if(GPU.InVBlank || GPU.DisplayOff)
                  dx_start = dx_end = 0;

               GPU.LineWidths[dest_line] = dmw;

               if (rhi_intf_is_type() == RHI_SOFTWARE)
               {
                  /* Convert the necessary variables to the upscaled version */
                  bool on_loan;
                  uint32_t y        = GPU.DisplayFB_CurLineYReadout;
                  uint32_t udmw     = dmw      * GPU.upscale_factor;
                  int32_t udx_start   = dx_start * GPU.upscale_factor;
                  int32_t udx_end     = dx_end   * GPU.upscale_factor;
                  int32_t ufb_x       = fb_x     * GPU.upscale_factor;

                  /* what the line is scanned from in VRAM: for the rest of
                   * a present that began before the console's vertical
                   * blank, the display start the console's field had (a
                   * present is one field's picture or the next's, whole) */
                  uint32_t vram_y   = y;
                  int32_t  vram_fbx = ufb_x;
                  const uint16_t *snap_row = NULL;
                  if (     GPU_UPDATE_STOCK && gpu_stock_latched
                        && !gpu_stock_line_blank
                        && !(GPU.DisplayMode & DISP_RGB24))
                  {
                     vram_y    = (y + gpu_stock_latch_y - GPU.DisplayFB_YStart)
                        & 0x1FF;
                     vram_fbx += ((int32_t)gpu_stock_latch_x
                           - (int32_t)GPU.DisplayFB_XStart) * 2
                        * (int32_t)GPU.upscale_factor;
                     snap_row  = gpu_stock_snap_row(vram_y);
                  }

                  /* The loan is as wide as line 0 was last frame. */
                  if (     dest_line == 0
                        && GPU.espec->loan
                        && GPU.surface == GPU.espec->loan
                        && (   (int32_t)dmw != GPU.espec->loan_dmw
                            || GPU.crop_window != GPU.espec->loan_win))
                     LeaveLoan();
                  on_loan = GPU.espec->loan && GPU.surface == GPU.espec->loan;
                  ScanoutCacheTarget(GPU.surface);

                  if (psx_gpu_rasterize_both_fields
                        && (GPU.DisplayMode & 0x24) == 0x24
                        && GPU.espec->InterlaceOn)
                  {
                     /* "Off" deinterlace mode in 480i: defer the
                      * VRAM read until end-of-frame so it doesn't
                      * race with polygon rasterisation in titles
                      * that double-buffer through dfe field
                      * gating.
                      *
                      * We also record the opposite field's
                      * VRAM-y / dest_line so the flush populates
                      * BOTH halves of the surface from current-
                      * frame VRAM contents (the LineSkipTest
                      * bypass guarantees both halves of VRAM are
                      * fresh).  This mirrors what the HW renderer
                      * does at scanout: a single contiguous
                      * rectangle read, no temporal split between
                      * fields, no comb on motion.
                      *
                      * Deliberately gated on InterlaceOn here -
                      * the opposite-field VRAM/dest math below
                      * (`<< 1`, `field_ram_readout`) is only
                      * meaningful in 480i.  In 240p the user-
                      * selected "Off" still flips the global flag
                      * (it's harmless for the rasteriser since
                      * LineSkipTest already short-circuits when
                      * the 0x24 bit isn't set) but the per-line
                      * scanout falls back to the immediate path
                      * to avoid writing corrupted opposite-field
                      * rows. */
                     if (deferred_scanout_count < DEFERRED_SCANOUT_MAX)
                     {
                        GPU_DeferredScanline *r =
                           &deferred_scanouts[deferred_scanout_count++];
                        const uint32_t opp_y = (GPU.DisplayFB_YStart
                              + (GPU.DisplayFB_CurYOffset << 1)
                              + (GPU.InVBlank ? 0 : !GPU.field_ram_readout))
                           & 0x1FF;
                        r->dest_line       = dest_line;
                        r->dest_line_other = dest_line ^ 1;
                        r->vram_y_native   = GPU.DisplayFB_CurLineYReadout;
                        r->vram_y_other    = opp_y;
                        r->dx_start        = dx_start;
                        r->dx_end          = dx_end;
                        r->fb_x            = fb_x;
                        r->dmw             = dmw;
                        r->start           = PM_PIC_START;
                        r->rgb24           = (GPU.DisplayMode & DISP_RGB24) != 0;
                     }
                     /* dest stays NULL; FrontIO_GPULineHook below
                      * will receive NULL pixels and skip the per-
                      * scanline lightgun colour sample for this
                      * frame.  Lightguns at upscale > 1x in 480i
                      * with OFF mode is a corner case that we
                      * accept as a known limitation. */
                  }
                  else
                  {
                     /* Margin zero-fill skip: if this dest_line's
                      * (dx_start, dx_end, dmw) hasn't changed since
                      * last frame AND nothing has invalidated the
                      * cache, the [0, udx_start) and [udx_end, udmw)
                      * regions of the row are still zero from the
                      * previous frame's writes - skip the memset
                      * and the trailing zero loop.  Only the active
                      * region needs to be (re)written by
                      * ReorderRGB_Var because VRAM may have changed
                      * since last frame. */
                     const bool skip_margin =
                            dest_line >= 0
                         && dest_line < GPU_DEST_LINE_MAX
                         && scanout_cache[dest_line].valid
                         && scanout_cache[dest_line].dx_start == dx_start
                         && scanout_cache[dest_line].dx_end   == dx_end
                         && scanout_cache[dest_line].dmw      == (uint32_t)dmw;

                     /* A patch's picture for this present is what is
                      * scanned, where it has the line */
                     const bool picture = GPU_UPDATE_STOCK && pm_pic.cur
                        && !(GPU.DisplayMode & DISP_RGB24)
                        && pm_pic_scan(GPU.surface, dest_line, y,
                              skip_margin, dx_start, dx_end, dmw, fb_x,
                              PM_PIC_START);

                     if (GPU_UPDATE_STOCK && pm_pic.open
                           && pm_pic.nlines < GPU_DEST_LINE_MAX)
                     {
                        pm_pic_line_t *l = &pm_pic.line[pm_pic.nlines++];
                        l->dest_line = (int16_t)dest_line;
                        l->y         = (uint16_t)y;
                        l->dx_start  = (int16_t)dx_start;
                        l->dx_end    = (int16_t)dx_end;
                        l->dmw       = (uint16_t)dmw;
                        l->fb_x      = (int16_t)fb_x;
                        l->start     = PM_PIC_START;
                        l->rgb24     = (GPU.DisplayMode & DISP_RGB24) != 0;
                        l->slot      = picture;
                     }

                     /* A line the console's beam has not reached: a
                      * display start set before it does is the line's */
                     if (GPU_UPDATE_STOCK && gpu_stock.on && !picture)
                     {
                        if (     !gpu_stock.in_vblank
                              || (GPU.DisplayMode & DISP_RGB24))
                           gpu_stock_nlines = 0;
                        if (     gpu_stock.in_vblank && gpu_stock_line_blank
                              && !(GPU.DisplayMode & DISP_RGB24)
                              && gpu_stock_nlines < GPU_DEST_LINE_MAX)
                        {
                           gpu_stock_line_t *sl =
                              &gpu_stock_line[gpu_stock_nlines++];
                           sl->dest_line = dest_line;
                           sl->y         = y;
                           sl->udx_start = udx_start;
                           sl->udx_end   = udx_end;
                           sl->udmw      = udmw;
                           sl->ufb_x     = ufb_x;
                        }
                     }

                     /* With the GPU thread running, it scans the line
                      * out in order with its drawing. */
                     if (picture)
                        ;
                     else if (GPU_UPDATE_STOCK && snap_row)
                     {
                        if (GPU.role == GPU_ROLE_FRONT)
                           gpu_thread_picture(GPU.surface, dest_line, vram_y,
                                 snap_row, 1024u * GPU.upscale_factor,
                                 skip_margin, udx_start, udx_end, udmw,
                                 vram_fbx, gpu_stock_snap_end);
                        else
                           gpu_scanout_picture(GPU.surface, dest_line,
                                 snap_row, 1024u * GPU.upscale_factor,
                                 skip_margin, udx_start, udx_end, udmw,
                                 vram_fbx, GPU.upscale_factor);
                     }
                     else if (GPU.role == GPU_ROLE_FRONT)
                        gpu_thread_scanout(GPU.surface, dest_line, vram_y,
                              (GPU.DisplayMode & DISP_RGB24) != 0,
                              skip_margin, udx_start, udx_end, udmw, vram_fbx);
                     else
                        gpu_scanout_line(GPU.surface, dest_line, vram_y,
                              (GPU.DisplayMode & DISP_RGB24) != 0,
                              skip_margin, udx_start, udx_end, udmw, vram_fbx,
                              GPU.vram, GPU.upscale_factor);

                     if (dest_line >= 0 && dest_line < GPU_DEST_LINE_MAX)
                        row_written[dest_line] = on_loan ? ROW_LOAN : ROW_OWN;
                     if (   on_loan
                         && (udx_end < 0 ? udx_start : MAX(udx_start, (int32_t)udmw))
                              < GPU.surface->x0 + GPU.surface->w)
                        loan_short = true;

                     /* Record geometry for next frame's skip check.
                      * dest_line bound was already validated above
                      * (GPU_DEST_LINE_MAX covers PAL 480i). */
                     if (dest_line >= 0 && dest_line < GPU_DEST_LINE_MAX)
                     {
                        scanout_cache[dest_line].dx_start = dx_start;
                        scanout_cache[dest_line].dx_end   = dx_end;
                        scanout_cache[dest_line].dmw      = (uint32_t)dmw;
                        scanout_cache[dest_line].valid    = true;
                     }

                     /* Line hooks index whole frame rows; a loan
                      * is never taken with a device that reads them. */
                     if (!on_loan)
                        dest = GPU.surface->pixels + ((dest_line * GPU.upscale_factor) * GPU.surface->pitch32);
                  }
               }

               dmw_width = dmw;
               pix_clock_offset = gpu_dots(488 - 146, dmc);
               pix_clock = gpu_dot_clock[GPU.HardwarePALType ? 1 : 0][dmc];
               pix_clock_div = gpu_dot_ratios[dmc];

               /* A light gun reads this line, or draws its crosshair on it:
                * the GPU thread scans it out first */
               if (dest && GPU.role == GPU_ROLE_FRONT
                     && FrontIO_LineNeedsPixels(PSX_FIO, GPU.scanline == 0))
                  gpu_thread_drain();

               FrontIO_GPULineHook(PSX_FIO,
                               sys_timestamp,
                               line_timestamp,
                               GPU.scanline == 0,
                               dest,
                               dmw_width,
                               pix_clock_offset,
                               pix_clock,
                               pix_clock_div,
                               surf_pitch,
                               GPU.upscale_factor);
            }
            else
            {
               FrontIO_GPULineHook(PSX_FIO,
                               sys_timestamp,
                               line_timestamp,
                               GPU.scanline == 0,
                               NULL,
                               0, 0, 0, 0,
                               surf_pitch,
                               GPU.upscale_factor);
            }

            if(!GPU.InVBlank)
               GPU.DisplayFB_CurYOffset = (GPU.DisplayFB_CurYOffset + 1) & 0x1FF;
         }

         /* Mostly so the next event time gets */
         /* recalculated properly in regards to our calls */
         if (!(GPU_UPDATE_STOCK && gpu_stock.on) && TIMER_LineEndsSeen())
            PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(sys_timestamp));

         /* to TIMER_SetVBlank() and TIMER_SetHRetrace(). */
      }  /* end if(!LineClockCounter) */

      if(TIMER_HBlankSeen() && !(GPU_UPDATE_STOCK && gpu_stock.on))
         gpu_blank_end(sys_timestamp);
   }  /* end while(gpu_clocks > 0) */

   /*puts("GPU Update End"); */

TheEnd:
   GPU.lastts = sys_timestamp;

   next_dt = GPU.LineClockCounter;
   if(TIMER_HBlankSeen() && !(GPU_UPDATE_STOCK && gpu_stock.on))
      next_dt = gpu_to_blank_end(GPU.LinePhase, GPU.LineClockCounter);

   {
      const int64_t left = ((int64_t)next_dt << 16) - GPU.GPUClockCounter
         + GPU.GPUClockRatio - 1;

      /* (a line's clocks fit 32 bits) */
      if (left >= 0 && left <= 0xFFFFFFFF && GPU.GPUClockRatio > 0)
      {
         static gpu_divide_t clock;
         next_dt = gpu_divided(&clock, (uint32_t)left,
               (uint32_t)GPU.GPUClockRatio);
      }
      else
         next_dt = left / GPU.GPUClockRatio;
   }

   if (next_dt < 1)          next_dt = 1;
   part_dt = next_dt;

   /* the console's own events come at their own times: its lines' ends,
    * and no further from the one before than the console's are */
   if (GPU_UPDATE_STOCK && gpu_stock.on)
   {
      const int32_t stock_dt = gpu_stock_next();

      if (part_dt > stock_dt)
         part_dt = stock_dt;
      regular = mode == GPU_UPD_EVENT && gpu_stock.left <= 0;
      if (regular)
      {
         gpu_stock.end_ts = sys_timestamp + stock_dt;
         gpu_stock.left   = stock_dt;
         if (gpu_stock.left > EventCycles)
            gpu_stock.left = EventCycles;
      }
      if (gpu_stock.left > 0 && next_dt > gpu_stock.left)
         next_dt = gpu_stock.left;
   }


   /* With nothing queued, nothing in progress and no timer counting the
    * dot clock, the EventCycles updates between here and the end of the
    * line would change nothing but the draw-time budget: the clock
    * accounting is exact over any span, and so is the budget's refill up
    * to its cap, with no command to spend it. (A look at the status in
    * between, which has whether it is paid: GPU_StatusUpToDate(). By the
    * console's own time it is refilled at the console's events, and has
    * to be at the cap.) Sleep until the line ends and
    * remember the grid point, so a write can resume the grid exactly
    * where it would have been. A caller catching up to the grid never
    * idles: the write that follows needs the regular cadence. */
   if (mode == GPU_UPD_EVENT)
   {
      if (psx_events_rephase)
      {
         GPU.idle_write_seen = false;
         GPU.idle_streak = 0;
      }
      else if (GPU.idle_write_seen)
      {
         GPU.idle_write_seen = false;
         GPU.idle_streak = 0;
      }
      else if (GPU.idle_streak < 2)
         GPU.idle_streak++;
   }

   quiet = mode == GPU_UPD_EVENT && GPU.idle_streak >= 2
       && GPU_BlitterFIFO.in_count == 0 && GPU.InCmd == INCMD_NONE
       && (!(GPU_UPDATE_STOCK && gpu_stock.on)
             || GPU.DrawTimeAvail >= (2*EventCycles << psx_gpu_overclock_shift))
       && !TIMER_DotClockActive();

   if (quiet && regular && part_dt > EventCycles)
   {
      /* The event keeps its regular EventCycles cadence but goes
       * virtual until the end of the line: nothing it would do there
       * changes anything, and the CPU need not stop for it. */
      gpu_unlazy_event();
      GPU.idle_virtual  = true;
      GPU.idle_last     = sys_timestamp;
      GPU.idle_line_end = sys_timestamp + part_dt;
      GPU.part_end      = GPU.idle_line_end;
      /* (the console's time, where it is kept, has lines of its own) */
      GPU.seen_ts       = GPU_UPDATE_STOCK && gpu_stock.on
         ? GPU.idle_line_end : GPU_NextSeen(sys_timestamp, part_dt);
      PSX_EventVirtual(PSX_EVENT_GPU, true);
      return(sys_timestamp + EventCycles);
   }

   /* DMA idles while the GPU has nothing to do, which its updates between
    * the GPU's own would find: over a line's blank too, which is shorter
    * than the cadence and has the GPU's event real */
   if (mode == GPU_UPD_EVENT && !quiet && !GPU.idle_virtual)
      DMA_WakeIdle();

   if (mode == GPU_UPD_EVENT && GPU.idle_virtual)
   {
      /* A real update at the end of the line while the event was
       * virtual: it is real from here (the list entry is re-armed by
       * the caller), and DMA comes back with it. */
      DMA_WakeVirtual();
      GPU.idle_virtual = false;
      PSX_EventVirtual(PSX_EVENT_GPU, false);
   }

   /* Drawing, the next update short of the part's end: nothing that
    * update or those after it up to the end do is seen without a
    * register's read or write, which brings the GPU up to date first, or
    * DMA's update, an event of its own; and none of them can make an
    * interrupt, no timer counting the dot clock. The processor goes on
    * to the part's end, or to the first it sees */
   if (mode == GPU_UPD_EVENT)
   {
      const int32_t seen = GPU_UPDATE_STOCK && gpu_stock.on
         ? sys_timestamp + part_dt : GPU_NextSeen(sys_timestamp, part_dt);

      if (seen > sys_timestamp + EventCycles
            && !TIMER_DotClockActive()
            && regular
            && !gpu_fifo_irq_word())
      {
         GPU.lazy = true;
         PSX_EventLazy(PSX_EVENT_GPU, true, seen);
      }
      else
         gpu_unlazy_event();
   }

   GPU.part_end = sys_timestamp + part_dt;
   if (next_dt > EventCycles) next_dt = EventCycles;

   return(sys_timestamp + next_dt);
}
