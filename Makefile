#Build architecture/variant string, possible values: x86, armv7le, etc...
PLATFORM ?= x86_64

#Build profile, possible values: release, debug, profile, coverage
BUILD_PROFILE ?= debug

CONFIG_NAME ?= $(PLATFORM)-$(BUILD_PROFILE)
OUTPUT_DIR = build/$(CONFIG_NAME)

#Four programs. Each .c file has its own main, so each becomes its own binary.
BINS = sensor_node actuator_ctrl ipc_security_broker telemetry_genai_client
TARGETS = $(addprefix $(OUTPUT_DIR)/,$(BINS))

#Compiler definitions

CC = qcc -Vgcc_nto$(PLATFORM)
CXX = q++ -Vgcc_nto$(PLATFORM)_cxx
LD = $(CC)

#User defined include/preprocessor flags and libraries

#INCLUDES += -I/path/to/my/lib/include
#INCLUDES += -I../mylib/public

#LIBS += -L/path/to/my/lib/$(PLATFORM)/usr/lib -lmylib
#LIBS += -L../mylib/$(OUTPUT_DIR) -lmylib

#Compiler flags for build profiles
CCFLAGS_release += -O2
CCFLAGS_debug += -g -O0 -fno-builtin
CCFLAGS_coverage += -g -O0 -ftest-coverage -fprofile-arcs
LDFLAGS_coverage += -ftest-coverage -fprofile-arcs
CCFLAGS_profile += -g -O0 -finstrument-functions
LIBS_profile += -lprofilingS

#Generic compiler flags (which include build type flags)
CCFLAGS_all += -Wall -fmessage-length=0
CCFLAGS_all += $(CCFLAGS_$(BUILD_PROFILE))
#Shared library has to be compiled with -fPIC
#CCFLAGS_all += -fPIC
LDFLAGS_all += $(LDFLAGS_$(BUILD_PROFILE))
LIBS_all += $(LIBS_$(BUILD_PROFILE))
DEPS = -Wp,-MMD,$(@:%.o=%.d),-MT,$@

#Macro to expand files recursively: parameters $1 -  directory, $2 -  extension, i.e. cpp
rwildcard = $(wildcard $(addprefix $1/*.,$2)) $(foreach d,$(wildcard $1/*),$(call rwildcard,$d,$2))

#Source list: every .c file under src/
SRCS = $(call rwildcard, src, c)

#Object files list
OBJS = $(addprefix $(OUTPUT_DIR)/,$(addsuffix .o, $(basename $(SRCS))))

#Compiling rule
$(OUTPUT_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) -c $(DEPS) -o $@ $(INCLUDES) $(CCFLAGS_all) $(CCFLAGS) $<

#Linking rules: one binary per source file
$(OUTPUT_DIR)/sensor_node: $(OUTPUT_DIR)/src/sensor_node.o
	$(LD) -o $@ $(LDFLAGS_all) $(LDFLAGS) $< $(LIBS_all) $(LIBS)

$(OUTPUT_DIR)/actuator_ctrl: $(OUTPUT_DIR)/src/actuator_ctrl.o
	$(LD) -o $@ $(LDFLAGS_all) $(LDFLAGS) $< $(LIBS_all) $(LIBS)

$(OUTPUT_DIR)/ipc_security_broker: $(OUTPUT_DIR)/src/ipc_security_broker.o
	$(LD) -o $@ $(LDFLAGS_all) $(LDFLAGS) $< $(LIBS_all) $(LIBS)

$(OUTPUT_DIR)/telemetry_genai_client: $(OUTPUT_DIR)/src/telemetry_genai_client.o
	$(LD) -o $@ $(LDFLAGS_all) $(LDFLAGS) $< $(LIBS_all) $(LIBS) -lsocket

#Rules section for default compilation and linking
all: $(TARGETS)

clean:
	rm -fr $(OUTPUT_DIR)

rebuild: clean all

#Inclusion of dependencies (object files to source and includes)
-include $(OBJS:%.o=%.d) 