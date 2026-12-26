BUILD_DIR = build
include $(N64_INST)/include/n64.mk

src = main.c
OBJS = $(src:%.c=$(BUILD_DIR)/%.o)

all: joetj-aux.z64

$(BUILD_DIR)/joetj-aux.elf: $(OBJS)

joetj-aux.z64: N64_ROM_TITLE="SC64 AUX Test"
joetj-aux.z64: $(BUILD_DIR)/joetj-aux.elf

run: joetj-aux.z64
	sc64deployer upload --reboot $<

clean:
	rm -rf $(BUILD_DIR) joetj-aux.z64

.PHONY: all clean run