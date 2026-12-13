# Xphasor self-test and benchmark for the NEORV32 (>= v1.13.8.2; for older versions use
# rtl/neorv32/legacy/neorv32_cpu_alu_cfu.vhd).
#
#   1. Copy ../../rtl/neorv32/neorv32_cpu_alu_cfu.vhd over $(NEORV32_HOME)/rtl/core/neorv32_cpu_alu_cfu.vhd
#   2. Enable the CFU in your processor instance: RISCV_ISA_Xcfu => true (and RISCV_ISA_M)
#   3. make NEORV32_HOME=/path/to/neorv32 clean_all exe                    (bootloader upload)
#      make NEORV32_HOME=/path/to/neorv32 SIM=1 clean_all install sim      (GHDL)
#   Other toolchain prefix: RISCV_PREFIX=riscv64-unknown-elf-   picolibc-based toolchain: PICOLIBC=1
#   (with picolibc, also comment out the two errno lines near the top of
#    $(NEORV32_HOME)/sw/lib/source/neorv32_newlib.c; they clash with picolibc's errno)
# Memory: about 21 KB of instruction memory (700 vectors) and 6 KB of data memory.

MARCH = rv32imc_zicsr_zifencei
EFFORT = -O2
USER_FLAGS += -I../../sw
USER_FLAGS += -Wl,--defsym,__neorv32_rom_size=32k
USER_FLAGS += -Wl,--defsym,__neorv32_ram_size=8k
ifdef SIM
USER_FLAGS += -DSIM
endif
ifdef PICOLIBC
USER_FLAGS += --specs=picolibc.specs
endif

NEORV32_HOME ?= ../../../neorv32
include $(NEORV32_HOME)/sw/common/common.mk
