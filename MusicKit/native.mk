# native.mk - build the MusicKit with its native synthesis engine, on macOS,
# using only make, clang and python3. Xcode is not needed.
#
#   make -f native.mk                   builds build/native/playscore
#   make -f native.mk examples          builds playpart and mixscorefiles there
#   make -f native.mk programs          builds the other examples, utilities and
#                                       applications in build/native/bin and
#                                       build/native/Applications
#   make -f native.mk check             tests it; takes about half a minute
#
# Everything is linked statically into one program. See Documentation/
# NativeSynthesis.md.

B        = build/native
F        = Frameworks
MIDI     = $(F)/PlatformDependent/MKPerformSndMIDI_MacOSX
AU       = $(F)/PlatformDependent/AudioUnits
CC       = clang
# The code predates C99 and ARC, and takes liberties with ints and pointers.
CFLAGS   = -g -O2 -std=gnu89 -fno-objc-arc -fno-strict-aliasing -w \
           -Wno-int-conversion $(DEFS)
# Sound files are read and written by macOS itself: see SndKit_Native.
DEFS     = -DHAVE_CONFIG_H -DHAVE_LIBSNDFILE=1 -I$(F)/SndKit_Native
LIBS     = -framework Cocoa -framework AudioToolbox -framework CoreAudio \
           -framework AudioUnit -framework CoreMIDI -framework CoreAudioKit \
           -framework Accelerate

# Files that are #imported by others, are duplicates, or need hardware or x86.
MK_SKIP  = noDVal.c ArielQP.m DSPSerialPortDevice.m _synthElementMethods.m \
           mtcMidi.m mtcMidiPrivate.m noteDispatcherMethods.m \
           noteRecorderMethods.m orchControl.m orchloopbeginUGInclude.m \
           parNames.m partialsDBInclude.m separateThread.m \
           synthElementCFuncs.m synthElementMethods.m timetagInclude.m
SND_SKIP = SndConditionLock.m vDSP.c
MK_SRC   = $(filter-out $(addprefix $(F)/MusicKit/,$(MK_SKIP)),\
             $(wildcard $(F)/MusicKit/*.m $(F)/MusicKit/*.c))
SND_SRC  = $(filter-out $(addprefix $(F)/SndKit/,$(SND_SKIP)),\
             $(wildcard $(F)/SndKit/*.m $(F)/SndKit/*.c))
DSP_SRC  = $(addprefix $(F)/MKDSP_Native/,dsp_native.c dsp_soundout.c dsp_stubs.m \
             DSPerror_gnustep.m) $(F)/SndKit_Native/sndfile_native.c
UG_SRC   = $(wildcard $(F)/MKUnitGenerators/*.m)
SP_SRC   = $(filter-out %/ArielQPMix.m,\
             $(wildcard $(F)/MKSynthPatches/*.m))
SRC      = $(MK_SRC) $(SND_SRC) $(DSP_SRC) $(UG_SRC) $(SP_SRC) \
           $(wildcard $(MIDI)/*.m $(MIDI)/*.c $(AU)/*.m)
OBJ      = $(patsubst %,$(B)/obj/%.o,$(basename $(notdir $(SRC))))
PLAY     = Utilities/ScorefileUtils/playscore.tproj/playscore_main.m
WRAP     = Utilities/nativewrap/nativewrap.py

vpath %.m $(F)/MusicKit $(F)/SndKit $(F)/MKDSP_Native $(F)/MKUnitGenerators \
          $(F)/MKSynthPatches $(MIDI) $(AU) $(dir $(PLAY)) $(dir $(WRAP)) $(B)/gen \
          Examples/playpart Examples/mixscorefiles
vpath %.c $(F)/MusicKit $(F)/SndKit $(F)/MKDSP_Native $(F)/SndKit_Native $(MIDI)

all: $(B)/playscore

ifneq ($(MAKECMDGOALS),clean)
-include $(B)/gen/leaves.mk
endif
LEAF_OBJ = $(patsubst %,$(B)/obj/%.o,$(NATIVE_UG_LEAVES))

$(B)/gen/leaves.mk: $(WRAP) $(F)/MKDSP_Native/dsp_native_ops.h \
                    $(wildcard Motorola56K/dsp/ugsrc/*.asm)
	python3 $(WRAP) . $(B)/gen
	@touch $@

# <MusicKit/...>, <SndKit/...> and so on, without frameworks.
$(B)/include: $(F)/MusicKit/MusicKitConfig.h
	@mkdir -p $(B)/obj $@/SndKit
	@ln -sfn "$(CURDIR)/$(F)/MusicKit" $@/MusicKit
	@ln -sfn "$(CURDIR)/$(F)/MKDSP_Native" $@/MKDSP
	@ln -sfn "$(CURDIR)/$(F)/MKUnitGenerators" $@/MKUnitGenerators
	@ln -sfn "$(CURDIR)/$(F)/MKSynthPatches" $@/MKSynthPatches
	@ln -sfn "$(CURDIR)/$(MIDI)" $@/MKPerformSndMIDI
	@ln -sf "$(CURDIR)"/$(F)/SndKit/*.h "$(CURDIR)"/$(AU)/*.h $@/SndKit/

$(F)/MusicKit/MusicKitConfig.h:
	./configure

INC = -I$(B)/include -I$(B)/gen -I$(<D) -I$(F)/MKDSP_Native -I$(MIDI) \
      -I$(B)/include/SndKit

$(B)/obj/%.o: %.m $(B)/gen/leaves.mk native.mk | $(B)/include
	$(CC) $(CFLAGS) $(INC) -MMD -c "$<" -o $@
$(B)/obj/%.o: %.c $(B)/gen/leaves.mk native.mk | $(B)/include
	$(CC) $(CFLAGS) $(INC) -MMD -c "$<" -o $@

$(B)/playscore: $(OBJ) $(LEAF_OBJ) $(B)/obj/playscore_main.o
	@echo linking $@
	@$(CC) -o $@ $^ $(LIBS)

$(B)/livetest: $(OBJ) $(LEAF_OBJ) $(B)/obj/livetest.o
	@echo linking $@
	@$(CC) -o $@ $^ $(LIBS)

# Two of the programs in Examples.
$(B)/playpart: $(OBJ) $(LEAF_OBJ) $(B)/obj/playpart.o $(B)/obj/playpart_main.o
	@echo linking $@
	@$(CC) -o $@ $^ $(LIBS)

$(B)/mixscorefiles: $(OBJ) $(LEAF_OBJ) $(B)/obj/mixscorefiles_main.o
	@echo linking $@
	@$(CC) -o $@ $^ $(LIBS)

examples: $(B)/playpart $(B)/mixscorefiles

# All the programs that can be built for today's macOS: see programs.py.
PROG_CFLAGS = -g -O2 -std=gnu99 -fno-objc-arc -fno-strict-aliasing -w \
              -Wno-int-conversion -Wno-implicit-function-declaration \
              -Wno-incompatible-function-pointer-types $(DEFS)
programs: $(OBJ) $(LEAF_OBJ) all examples
	@echo $(OBJ) $(LEAF_OBJ) > $(B)/obj/library.txt
	@python3 Utilities/nativewrap/programs.py $(B) $(B)/obj/library.txt \
	    $(PROG_CFLAGS) -I$(B)/include -I$(B)/gen -I$(F)/MKDSP_Native -I$(MIDI) \
	    -I$(B)/include/SndKit -- $(LIBS)

check: $(B)/playscore $(B)/livetest examples
	python3 Utilities/nativewrap/check.py $(B)/playscore $(B)/livetest Music/Scorefiles \
	    $(B)/check

clean:
	rm -rf $(B)

-include $(wildcard $(B)/obj/*.d)
.PHONY: all check clean examples programs
