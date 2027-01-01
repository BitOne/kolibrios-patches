CC = i686-w64-mingw32-gcc
B ?= build
CFLAGS = -std=gnu11 -Os -ffunction-sections $(DATASEC) -march=pentium-m -mno-sse -mno-mmx -msoft-float -mpreferred-stack-boundary=2 \
	-ffreestanding -fno-builtin -fno-strict-aliasing -fno-asynchronous-unwind-tables -fno-ident \
	-fno-stack-protector -Wall -Wno-attributes -Wframe-larger-than=1500 \
	-Icompat -I. -Iath5k
DATASEC = -fdata-sections

CORE = core.c net80211/sta.c net80211/crypto.c
ATH5K = ath5k_card.c hw.c $(wildcard ath5k/*.c)
WIFISIM = sim_card.c
DRIVERS = ATH5K WIFISIM

all: $(addprefix $(B)/,$(addsuffix .SYS,$(DRIVERS)))

$(foreach d,$(DRIVERS),$(eval $(B)/$d.SYS: $(patsubst %.c,$(B)/%.o,$(CORE) $($d))))

$(addprefix $(B)/,$(addsuffix .SYS,$(DRIVERS))): $(B)/%.SYS: $(B)/kos.o $(B)/libcore.a drv.lds
	$(CC) -nostdlib -shared -s -Wl,--gc-sections -Wl,-T,drv.lds -Wl,--subsystem,native -Wl,--image-base,0 \
		-Wl,--file-alignment,512 -Wl,--section-alignment,4096 -Wl,--no-insert-timestamp \
		-Wl,--disable-dynamicbase -Wl,-e,_drvEntry -Wl,-Map,$(B)/$*.map \
		-o $@ $(filter %.o,$^) $(B)/libcore.a -lgcc

$(B)/libcore.a: core.def
	@mkdir -p $(@D)
	cp $< $(@D)/ && cd $(@D) && i686-w64-mingw32-dlltool -d core.def -l libcore.a

$(B)/%.o: %.c $(wildcard *.h ath5k/*.h net80211/*.h compat/*.h)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/kos.o: kos.S
	@mkdir -p $(@D)
	$(CC) -c $< -o $@

clean:
	rm -rf $(B)
.PHONY: all clean
.DELETE_ON_ERROR:
$(B)/core.o: DATASEC =
$(B)/net80211/crypto.o: CFLAGS += -O2 -fomit-frame-pointer
