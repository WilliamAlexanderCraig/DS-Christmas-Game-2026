#-------------------------------------------------------------------------------
# grit asset conversion: drop .png / .bmp files here, include the generated
# .h with  #include "sprites.h"  (or whatever you call it)
#-------------------------------------------------------------------------------
.PHONY: all clean

export PATH	:=	$(DEVKITPRO)/tools/bin:$(PATH)
export GRIT	:=	grit

all: $(addsuffix .s,$(patsubst %.png,%,$(filter %.png,$(wildcard *.png)))) \
     $(addsuffix .s,$(patsubst %.bmp,%,$(filter %.bmp,$(wildcard *.bmp))))

%.s: %.png
	$(GRIT) $< -o $@

%.s: %.bmp
	$(GRIT) $< -o $@

clean:
	@rm -f *.s *.h
