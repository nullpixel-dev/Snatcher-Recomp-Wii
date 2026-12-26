# Snatcher for the Wii, on its own:   make -C wii      (first: tools/make_gen.sh DISC.cue)
# Needs devkitPPC and libogc (DEVKITPPC, DEVKITPRO; pacman -S wii-dev) and python3. Makes wii/build/boot.dol
ifeq ($(strip $(DEVKITPPC)),)
$(error DEVKITPPC is not set: install devkitPro (wii-dev), then: export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC)
endif
comma   := ,
ROOT    := $(abspath ..)
OUT     := $(abspath build)
GEN     := $(ROOT)/work/snatcher/gen
GENSRC  := $(wildcard $(GEN)/*.cpp)
ifneq ($(filter kit,$(MAKECMDGOALS)),) # (the builder's engine: no game code in it, but a place for it)
OUT     := $(abspath build-kit)
GENSRC  :=
INTERPRET := 1
endif
CXX     := $(DEVKITPPC)/bin/powerpc-eabi-g++
ELF2DOL := $(DEVKITPRO)/tools/bin/elf2dol
MACHDEP := -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float
TUNE    := -fno-math-errno -fno-trapping-math -fno-stack-protector -DNDEBUG -ffunction-sections -fdata-sections -flto=auto -fuse-linker-plugin
CXXFLAGS := -std=gnu++20 -g -fsigned-char -w $(MACHDEP) $(TUNE) -DSPELUNK_WII -DSPELUNK_CAVE68K \
           -I$(ROOT) -I$(ROOT)/machine -I$(ROOT)/runtime -I$(ROOT)/shared -I$(GEN) -I$(DEVKITPRO)/libogc/include
LDFLAGS := -g $(MACHDEP) $(TUNE) -O3 -Wl,--gc-sections -L$(DEVKITPRO)/libogc/lib/wii
LIBS    := -lfat -lwiiuse -lbte -logc -lm
SRC     := machine/segacd.cpp machine/segacd_scene.cpp machine/segacd_disc.cpp machine/m68k.cpp runtime/recomp_segacd.cpp \
           third_party/ymfm_opn.cpp third_party/ymfm_ssg.cpp third_party/ymfm_adpcm.cpp \
           wii/main_segacd.cpp wii/gx_segacd.cpp shared/mem2.cpp shared/wii_audio.cpp
ifeq ($(GENSRC)$(INTERPRET)$(filter clean,$(MAKECMDGOALS)),)
$(error the game is not translated yet: run tools/make_gen.sh DISC.cue first (INTERPRET=1 builds without it, far too slow to play))
endif
ifneq ($(filter kit,$(MAKECMDGOALS)),)
SRC     += runtime/gen_slot.cpp
CXXFLAGS += -G0 -DSNATCHER_KIT
LDFLAGS += $(addprefix -Wl$(comma)-u$(comma),$(shell python3 $(ROOT)/tools/make_kit.py --needed))
else ifeq ($(GENSRC),) # (nothing translated yet: the interpreter runs the game, too slowly to be of use on a Wii)
SRC     += runtime/no_blocks68k.cpp runtime/no_segacd_sums.cpp
endif
OBJS    := $(patsubst %.cpp,$(OUT)/%.o,$(SRC)) $(patsubst $(GEN)/%.cpp,$(OUT)/gen/%.o,$(GENSRC))

all: $(OUT)/boot.dol
$(OUT)/gen/%.o: $(GEN)/%.cpp
	@mkdir -p $(dir $@) && echo CXX $(notdir $<) && $(CXX) -Os $(CXXFLAGS) -MMD -c $< -o $@
$(OUT)/%.o: $(ROOT)/%.cpp
	@mkdir -p $(dir $@) && echo CXX $(notdir $<) && $(CXX) -O3 $(CXXFLAGS) -MMD -c $< -o $@
$(OUT)/boot.dol: $(OBJS)
	@echo LINK && $(CXX) $(LDFLAGS) $(OBJS) $(LIBS) -o $(OUT)/snatcher.elf && $(ELF2DOL) $(OUT)/snatcher.elf $@ && ls -l $@
# make -C wii kit: ../kit, for the builder (builder/)
$(OUT)/runtime/gen_slot.o: $(ROOT)/runtime/gen_slot.cpp
	@mkdir -p $(dir $@) && echo CXX $(notdir $<) && $(CXX) -O2 $(CXXFLAGS) -fno-lto -c $< -o $@
kit: $(OUT)/boot.dol
	python3 $(ROOT)/tools/make_kit.py $(OUT)/snatcher.elf $(OUT)/boot.dol $(ROOT)/kit
.PHONY: all kit clean
clean:
	rm -rf build build-kit
-include $(OBJS:.o=.d)
