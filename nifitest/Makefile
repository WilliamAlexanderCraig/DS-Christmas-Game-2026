# nifitest - BlocksDS build. Two ROMs from one source:
#   make ROLE=host    -> nifitest_host.nds
#   make ROLE=client  -> nifitest_client.nds
BLOCKSDS            ?= /opt/data/nds-dev/wonderful/thirdparty/blocksds/core
BLOCKSDSEXT         ?= /opt/data/nds-dev/wonderful/thirdparty/blocksds/external
WONDERFUL_TOOLCHAIN ?= /opt/data/nds-dev/wonderful

ROLE        ?= host
NAME        := nifitest_$(ROLE)
SOURCEDIRS  := source
INCLUDEDIRS :=
LIBDIRS     += $(BLOCKSDS)/libs/dswifi
LIBS        := -lnds9 -ldswifi9
# picolibc has printf but not newlib's integer-only iprintf alias
DEFINES     := -Diprintf=printf -DROLE_HOST=$(if $(filter host,$(ROLE)),1,0)

include $(BLOCKSDS)/sys/default_makefiles/rom_arm9arm7/Makefile.arm9

ROM := nifitest_$(ROLE).nds

.PHONY: all rom
all: $(ROM)
rom: $(ROM)

$(ROM): $(ELF)
	@echo "  NDSTOOL $@"
	$(BLOCKSDS)/tools/ndstool/ndstool -c $@ \
		-7 $(BLOCKSDS)/sys/default_arm7/arm7.elf -9 $(ELF) \
		-b $(BLOCKSDS)/sys/icon.bmp "nifitest $(ROLE)"
	@# ndstool writes a power-of-two capacity in the header; melonDS reads to it, so pad the file to match.
	truncate -s 262144 $@
