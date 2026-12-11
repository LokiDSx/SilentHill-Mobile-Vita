# PSP build of the Silent Hill: The Escape (2D) player.
TARGET = SilentHillEscape
TEXT = $(if $(wildcard ../src/esc_text.c),../src/esc_text.o,../src/esc_text_none.o)
OBJS = main_psp.o ../src/esc_host.o $(TEXT) ../src/jvm.o ../src/midp.o ../src/sound.o
INCDIR = ../src
CFLAGS = -O2 -G0 -w
ASFLAGS = $(CFLAGS)
LIBS = -lpspaudio -lpspctrl -lpsppower -lpsprtc -lpspgu -lpspdisplay -lpspge -lm
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Silent Hill: The Escape
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
