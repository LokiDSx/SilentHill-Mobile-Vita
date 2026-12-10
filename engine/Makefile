TARGET = SilentHillOrphan
OBJS = src/main_psp.o src/game.o src/ink.o src/sound.o
INCDIR = src
CFLAGS = -O2 -G0 -Wall -Wno-misleading-indentation -Wno-unused-function
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)
LIBS = -lpspaudio -lpspctrl -lpsppower -lpsprtc -lpspdisplay -lpspge -lm
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Silent Hill: Orphan
PSP_EBOOT_ICON = ICON0.PNG
PSP_EBOOT_PIC1 = PIC1.PNG
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
