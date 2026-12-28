ROOT := ../..
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -fwrapv
# PGXP_DIAG=1 so the counters the range harness reads are actually compiled
# in; they are absent from a default (shipping) build by design.
CPPFLAGS := -DPGXP_DIAG=1 -I$(ROOT) -I$(ROOT)/pgxp -I$(ROOT)/libretro-common/include

# Links the real PGXP sources, so the code under test is the shipping code
# rather than a copy of it.
PGXP_SRC := $(ROOT)/pgxp/pgxp_gpu.c $(ROOT)/pgxp/pgxp_gte.c \
            $(ROOT)/pgxp/pgxp_cpu.c $(ROOT)/pgxp/pgxp_cpu_dispatch.c \
            $(ROOT)/pgxp/pgxp_mem.c \
            $(ROOT)/pgxp/pgxp_main.c $(ROOT)/pgxp/pgxp_value.c

all: oracle transport range precision isolation gte_projection state plain

oracle: oracle.c $(PGXP_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ oracle.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

range: range.c $(PGXP_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ range.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

transport: transport.c $(PGXP_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ transport.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

gte_projection: gte_projection.c $(PGXP_SRC) $(ROOT)/mednafen/psx/gte.c stub_patch.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -iquote$(ROOT)/mednafen/psx -iquote$(ROOT)/mednafen -o $@ gte_projection.c $(PGXP_SRC) $(ROOT)/mednafen/psx/gte.c stub_patch.c -lm

state: state.c $(PGXP_SRC) $(ROOT)/mednafen/psx/gte.c stub_patch.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -iquote$(ROOT)/mednafen/psx -iquote$(ROOT)/mednafen -o $@ state.c $(PGXP_SRC) $(ROOT)/mednafen/psx/gte.c stub_patch.c -lm \
		-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc

precision: precision.c $(PGXP_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ precision.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

isolation: isolation.c $(PGXP_SRC)
	$(CC) $(CFLAGS) $(CPPFLAGS) -DHAVE_LIGHTREC=1 -o $@ isolation.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

plain: plain.c $(PGXP_SRC) $(ROOT)/pgxp/pgxp_plain.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ plain.c $(PGXP_SRC) stub_log.c stub_patch.c -lm

check: oracle transport range precision isolation gte_projection state plain
	./oracle
	@echo
	./transport
	@echo
	./range
	@echo
	./gte_projection
	@echo
	./state
	./precision
	./isolation
	./plain

clean:
	rm -f oracle transport range precision isolation gte_projection state plain

.PHONY: all check clean
