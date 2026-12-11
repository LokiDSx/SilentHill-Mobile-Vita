TARGET = SilentHill3D
GEN = $(wildcard ../recomp/gen/sh_code*.c) ../recomp/gen/sh_table.c
HOST = ../host/rt.c ../host/hle.c ../host/jni.c ../host/gles.c ../host/tri.c ../host/be_gu.c ../host/plat.c ../host/texts.c \
       ../host/app.c ../host/snd.c ../host/snd_table.c ../host/ui.c ../host/ui2d.c ../host/main_psp.c
OBJS = $(GEN:.c=.o) $(HOST:.c=.o)
INCDIR = ../host ../recomp ../recomp/gen
CFLAGS = -O2 -G0 -w -fno-strict-aliasing
ASFLAGS = $(CFLAGS)
LIBS = -lpspgu -lpspaudio -lpspctrl -lpsppower -lpsprtc -lpspdisplay -lpspge -lm
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Silent Hill: The Escape (3D)
PSP_EBOOT_ICON = ICON0.PNG
PSP_EBOOT_PIC1 = PIC1.PNG
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
