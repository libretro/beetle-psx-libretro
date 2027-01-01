/* The dynarec's side of the console: what recompiled code calls to reach
 * the devices and the GTE at the processor's time, and the loop that runs
 * it between events. Included by cpu.c, once for each of the two builds
 * of it (as cpu_run.h is for the interpreter): the console's own, and the
 * one that knows free code (CPU_SetFreeRanges, CPU_FreeSection), chosen
 * when the dynarec is made. cpu.c defines LR_NAME(), LR_FREE, LR_NOW(),
 * LR_NOW_READ() and LR_READ_DONE() before each inclusion. */

#if LR_FREE
/* How long a section's code goes on between two looks at the events: no time
 * passes in it, so not by the next one's. What ends it, has it wait or makes
 * an event due at its time stops it at once (lightrec_set_exit_flags). */
#define LR_SECTION_CYCLES 0x8000

/* A device's read or write has reached the next event: the dynarec stops
 * at once, unless that event is the scan's own line end alone, where the
 * console does not stop (PSX_ScanStop): it stops where its block ends, as
 * it does there without the access, and takes no interrupt there */
static void reset_target_cycle_count_free(struct lightrec_state *state,
      int32_t timestamp)
{
   if (timestamp >= next_event_ts)
   {
      if (!PSX_ScanStop(timestamp))
         lightrec_set_exit_flags(state, LIGHTREC_EXIT_CHECK_INTERRUPT);
   }
   /* (free code's cycles are none of the console's) */
   else if (!LR_IN_FREE())
      lightrec_lower_target(state, next_event_ts);
}

/* And a read, whose time is the dynarec's count from here (not free code's,
 * whose own does not move) */
static void read_done_free(struct lightrec_state *state, int32_t timestamp)
{
   if (MDFN_UNLIKELY(LR_IN_FREE()))
      reset_target_cycle_count_free(state, timestamp);
   else if (timestamp < next_event_ts)
   {
      lightrec_access_done(state, timestamp, false);
      lightrec_lower_target(state, next_event_ts);
   }
   else
      lightrec_access_done(state, timestamp, !PSX_ScanStop(timestamp));
}
#endif

static void LR_NAME(cop2_op)(struct lightrec_state *state, uint32_t func)
{
   if (MDFN_UNLIKELY(!cp2_ops[func & 0x3f]))
   {
      osd_message(3, RETRO_LOG_WARN,
            RETRO_MESSAGE_TARGET_LOG, RETRO_MESSAGE_TYPE_NOTIFICATION_ALT,
            "Invalid CP2 function %u\n", func);
   }
   else
   {
      /* Honour the GTE op cycle latency that the interpreter records
       * via gte_ts_done.  GTE_Instruction returns (cycles - 1); the
       * interpreter tracks completion as
       *   gte_ts_done = timestamp + GTE_Instruction(func);
       * (cpu.c BEGIN_OPF(COP2)/0x10..0x1F).  Lightrec previously
       * dropped the return value, so any subsequent MFC2/CFC2 issued
       * by recompiled code returned the GTE result without the proper
       * stall, while the interpreter blocked on the latency. */
      int32_t timestamp = LR_NOW(state);
      int32_t latency   = GTE_Instruction(func);
      if (timestamp < gte_ts_done)
         timestamp = gte_ts_done;
      gte_ts_done = timestamp + latency;
   }
}

static void LR_NAME(hw_write_byte)(struct lightrec_state *state,
		uint32_t opcode, void *host,	uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	PSX_MemWrite8(timestamp, mem, val);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static void LR_NAME(pgxp_hw_write_byte)(struct lightrec_state *state,
		uint32_t opcode, void *host,	uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	PSX_MemWrite8(timestamp, mem, val);

	PGXP_CPU_SB(opcode, val, mem);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static void LR_NAME(hw_write_half)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	PSX_MemWrite16(timestamp, mem, val);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static void LR_NAME(pgxp_hw_write_half)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	PSX_MemWrite16(timestamp, mem, val);

	PGXP_CPU_SH(opcode, val, mem);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static void LR_NAME(hw_write_word)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	PSX_MemWrite32(timestamp, mem, val);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static void LR_NAME(pgxp_hw_write_word)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem, uint32_t val)
{
	int32_t timestamp = LR_NOW(state);

	/* PGXP's value goes with the word: the GPU reads it from the
	 * port as the word is written */
	switch (opcode >> 26){
		case OP_SWL:
			PGXP_CPU_SWL(opcode, val, mem + (opcode & 0x3));
			break;
		case OP_SW:
			PGXP_CPU_SW(opcode, val, mem);
			break;
		case OP_SWR:
			PGXP_CPU_SWR(opcode, val, mem + (opcode & 0x3));
			break;
		case OP_SWC2:
			PGXP_GTE_SWC2(opcode, val, mem);
			break;
		default:
			break;
	}

	PSX_MemWrite32(timestamp, mem, val);

	LR_NAME(reset_target_cycle_count)(state, timestamp);
}

static uint8_t LR_NAME(hw_read_byte)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 1);
	uint8_t val       = PSX_MemRead8(&timestamp, mem);

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static uint8_t LR_NAME(pgxp_hw_read_byte)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 1);
	uint8_t val       = PSX_MemRead8(&timestamp, mem);

	if((opcode >> 26) == OP_LB)
		PGXP_CPU_LB(opcode, val, mem);
	else
		PGXP_CPU_LBU(opcode, val, mem);

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static uint16_t LR_NAME(hw_read_half)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 2);
	uint16_t val      = PSX_MemRead16(&timestamp, mem);

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static uint16_t LR_NAME(pgxp_hw_read_half)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 2);
	uint16_t val      = PSX_MemRead16(&timestamp, mem);

	if((opcode >> 26) == OP_LH)
		PGXP_CPU_LH(opcode, val, mem);
	else
		PGXP_CPU_LHU(opcode, val, mem);

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static uint32_t LR_NAME(hw_read_word)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 4);
	uint32_t val      = PSX_MemRead32(&timestamp, mem);

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static uint32_t LR_NAME(pgxp_hw_read_word)(struct lightrec_state *state,
		uint32_t opcode, void *host, uint32_t mem)
{
	int32_t timestamp = LR_NOW_READ(state, mem, 4);
	uint32_t val      = PSX_MemRead32(&timestamp, mem);

	switch (opcode >> 26)
	{
		case OP_LWL:
			//TODO: OR with masked register
			PGXP_CPU_LWL(opcode, val << (24-(opcode & 0x3)*8), mem + (opcode & 0x3));
			break;
		case OP_LW:
			PGXP_LoadDeviceWord(opcode, val, mem);
			break;
		case OP_LWR:
			//TODO: OR with masked register
			PGXP_CPU_LWR(opcode, val >> ((opcode & 0x3)*8), mem + (opcode & 0x3));
			break;
		case OP_LWC2:
			PGXP_GTE_LWC2(opcode, val, mem);
			break;
		default:
			break;
	}

	/* PSX_MemRead* may have moved the timestamp */
	LR_READ_DONE(state, timestamp);

	return val;
}

static struct lightrec_mem_map_ops LR_NAME(pgxp_hw_regs_ops) = {
	.sb = LR_NAME(pgxp_hw_write_byte),
	.sh = LR_NAME(pgxp_hw_write_half),
	.sw = LR_NAME(pgxp_hw_write_word),
	.lb = LR_NAME(pgxp_hw_read_byte),
	.lh = LR_NAME(pgxp_hw_read_half),
	.lw = LR_NAME(pgxp_hw_read_word),
};

static struct lightrec_mem_map_ops LR_NAME(hw_regs_ops) = {
	.sb = LR_NAME(hw_write_byte),
	.sh = LR_NAME(hw_write_half),
	.sw = LR_NAME(hw_write_word),
	.lb = LR_NAME(hw_read_byte),
	.lh = LR_NAME(hw_read_half),
	.lw = LR_NAME(hw_read_word),
};

#if LR_FREE
/* The free code at *PC run to its end at *timestamp, the time it takes
 * none of, or to a wait in it (time passes to the next event): whether
 * the interrupt waiting is then taken (not once a section is open, which
 * holds it) */
static bool LR_NAME(lightrec_free_to_end)(uint32_t *PC, int32_t *timestamp)
{
   while (cpu_is_free(*PC))
   {
      lightrec_reset_cycle_count(lightrec_state, *timestamp);
      if (next_interpreter > 0 || psx_dynarec == DYNAREC_RUN_INTERPRETER)
         *PC = lightrec_run_interpreter(lightrec_state, *PC, *timestamp);
      else if (psx_dynarec == DYNAREC_EXECUTE)
         *PC = lightrec_execute(lightrec_state, *PC, *timestamp);
      else
         return true;
      if (cpu_free_section)
         return false;
      if (cpu_Idle)
      {
         /* the code waits: time passes, as the loop has it, and the
          * interrupt is taken where the wait is */
         cpu_Idle = false;
         CPU_RecalcIPCache();
         if (*timestamp < next_event_ts)
            *timestamp = next_event_ts;
         return true;
      }
      if (lightrec_exit_flags(lightrec_state)
            & (LIGHTREC_EXIT_SEGFAULT | LIGHTREC_EXIT_NOMEM))
         return false;
   }
   return !Halted;
}
#endif

static int32_t LR_NAME(lightrec_plugin_execute)(PS_CPU *self, int32_t timestamp)
{
   uint32_t PC;
   uint32_t new_PC;
   uint32_t new_PC_mask;
   uint32_t LDWhich;
   uint32_t LDValue;
   uint32_t      flags = LIGHTREC_EXIT_NORMAL;
   /* As the events last ran: an interrupt was pending already (the
    * stop's own check below left it). Otherwise one the events raised is
    * taken at once, those at the end of the frame before too */
   bool          pending_before = false;

   (void)self;
   (void)new_PC_mask;

   BACKING_TO_ACTIVE;

   /* GPR_full is laid out as [GPR[0..31], LO, HI, LD_Dummy].
    * lightrec's u32 regs[34] expects [r0..r31, LO, HI] in that
    * exact order, so the first 34 entries of GPR_full are a
    * direct match - no scratch buffer required. The
    * LD_Dummy slot at [34] is past lightrec's view and stays
    * intact across the call. */
   memcpy(lightrec_regs->gpr,&s_cpu.GPR_full,sizeof(lightrec_regs->gpr));

   /* COP0 is lightrec's own file, lent (CPU_SwitchCP0): exceptions,
    * IRQs and savestates read and write it in place. */
   do
   {
#ifdef LIGHTREC_DEBUG
      uint32_t oldpc = PC;
#endif
#if LR_FREE
      /* time passed by a wait, which free code may be in */
      bool passed = false;

      if (MDFN_UNLIKELY(cpu_later_over))
         PC = cpu_later_end(lightrec_regs->gpr);
      else if (MDFN_UNLIKELY(cpu_later_due) && cpu_later_ready(PC))
         PC = cpu_later_begin(lightrec_regs->gpr, PC, timestamp);
#endif
      /* An interrupt the events just run raised is taken before the next
       * instruction, as the interpreter takes it, and not at the stop
       * after, wherever that falls: how far that is would depend on how
       * many stops the devices make */
      if (!pending_before && !Halted &&
          (CP0.SR & CP0.CAUSE & 0xFF00) && (CP0.SR & 1)
#if LR_FREE
          && !cpu_free_section
          && (!cpu_is_free(PC)
             || LR_NAME(lightrec_free_to_end)(&PC, &timestamp))
#endif
          )
         PC = CPU_Exception(EXCEPTION_INT, PC, PC, 0);

#if LR_FREE
      if (MDFN_UNLIKELY(cpu_poll.vsync != NULL)
            && (PC == cpu_poll.vsync->head || PC == cpu_poll.vsync_test)
            && !Halted)
         timestamp = lightrec_poll_vsync(PC, timestamp);
#endif
      lightrec_reset_cycle_count(lightrec_state, timestamp);

      if (Halted)
      {
#if LR_FREE
         passed = true;
         /* (time passes, and devices may write) */
         if (cpu_keep)
            cpu_keep_complete();
#endif
         timestamp = next_event_ts;
         lightrec_reset_cycle_count(lightrec_state, timestamp);
         flags = LIGHTREC_EXIT_NORMAL;
      }
      else
      {
         int32_t until = next_event_ts;
#if LR_FREE
         if (cpu_free_section)
            until = timestamp + LR_SECTION_CYCLES;
#endif
         if (next_interpreter > 0 || psx_dynarec == DYNAREC_RUN_INTERPRETER)
            PC = lightrec_run_interpreter(lightrec_state, PC, until);
         else if (psx_dynarec == DYNAREC_EXECUTE)
            PC = lightrec_execute(lightrec_state, PC, until);

         timestamp = lightrec_current_cycle_count(lightrec_state);
         flags = lightrec_exit_flags(lightrec_state);

#if LR_FREE
         /* a free section's code counted cycles: its time is the one it
          * was opened at */
         if (cpu_free_section)
            timestamp = cpu_free_section_ts;
#endif

         if (cpu_Idle)
         {
#if LR_FREE
            passed = true;
#endif
            cpu_Idle = false;
            CPU_RecalcIPCache();
            if (timestamp < next_event_ts)
               timestamp = next_event_ts;
#if LR_FREE
            if (cpu_free_section)
               cpu_free_section_ts = timestamp;
#endif
         }
      }

      if (flags & (LIGHTREC_EXIT_SEGFAULT|LIGHTREC_EXIT_NOMEM)) {
         if (flags & LIGHTREC_EXIT_NOMEM)
            log_cb(RETRO_LOG_ERROR, "Out of memory at cycle 0x%08x\n", timestamp);
         else
            log_cb(RETRO_LOG_ERROR, "Segfault at cycle 0x%08x\n", timestamp);

         /* The interpreter takes over from the next run */
         psx_dynarec = DYNAREC_DISABLED;
         break;
      }
      else if (flags & LIGHTREC_EXIT_SYSCALL)
      {
         PC = CPU_Exception(EXCEPTION_SYSCALL, PC, PC, 0);
      }
      else if (flags & LIGHTREC_EXIT_BREAK)
         PC = CPU_Exception(EXCEPTION_BP, PC, PC, 0);
      else if (flags & LIGHTREC_EXIT_UNKNOWN_OP)
         PC = lightrec_exception(PC);

#ifdef LIGHTREC_DEBUG
      if (timestamp >= lightrec_begin_cycles && PC != oldpc)
         print_for_big_ass_debugger(timestamp, PC);
#endif
      if (!Halted &&
          (CP0.SR & CP0.CAUSE & 0xFF00) && (CP0.SR & 1)
#if LR_FREE
          && !cpu_free_section
          /* and not at a free range's instruction before time passes in it:
           * that code is run to its end now, at no time, and the
           * interrupt taken at the game's instruction after it, where
           * this stop has it without the patch */
          && (passed || !cpu_is_free(PC)
             || LR_NAME(lightrec_free_to_end)(&PC, &timestamp))
#endif
          )
      {
         /* Handle software interrupts */
         PC = CPU_Exception(EXCEPTION_INT, PC, PC, 0);
      }
      /* (one that waits for a DMA to let the processor go on is taken as
       * that ends) */
      pending_before = !Halted
         && (CP0.SR & CP0.CAUSE & 0xFF00) && (CP0.SR & 1);
#if LR_FREE
   } while (MDFN_LIKELY(cpu_free_events(timestamp)));
   /* between runs the frontend may write the console's RAM */
   if (cpu_keep)
      cpu_keep_complete();
#else
   } while (MDFN_LIKELY(PSX_EventHandler(timestamp)));
#endif

   memcpy(&s_cpu.GPR_full,lightrec_regs->gpr,sizeof(lightrec_regs->gpr));

   /* lightrec has no branch-delay pipeline state and never exits
    * mid-delay-slot, so the next instruction is always PC + 4.  The
    * new_PC local is otherwise left at whatever BACKING_TO_ACTIVE
    * loaded - the power-on value on a pure-dynarec session - and
    * ACTIVE_TO_BACKING would write that stale value into
    * BACKED_new_PC.  Savestates taken from a dynarec session then
    * carry a poisoned next-PC: resuming them under the Beetle
    * interpreter executes one instruction at BACKED_PC and "branches"
    * to the stale BACKED_new_PC (0xBFC00004 = BIOS reset path),
    * rebooting the machine instead of resuming. */
   new_PC = PC + 4;

   ACTIVE_TO_BACKING;

   return timestamp;
}
