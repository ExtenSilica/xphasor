-- ================================================================================ --
-- Xphasor - NEORV32 integration (Custom Functions Unit adapter)                   --
-- -------------------------------------------------------------------------------- --
-- Decodes CUSTOM-0 R-type instructions with funct7 = 0000010 and funct3 = 0xx and   --
-- starts xphasor_core. Every other instruction routed to the CFU (other funct7,   --
-- funct3 = 1xx, CUSTOM-1) never gets valid_o, so the CPU raises an illegal-        --
-- instruction exception after its CFU timeout (see docs/spec.md, reserved codes).  --
-- The rs3_i port (NEORV32 >= v1.13.8.2) is inserted by rtl/gen_dropin.py.        --
--                                                                                  --
-- Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0                  --
-- ================================================================================ --

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity neorv32_cpu_alu_cfu is
  port (
    clk_i    : in  std_ulogic;
    rstn_i   : in  std_ulogic;
    start_i  : in  std_ulogic;
    inst_i   : in  std_ulogic_vector(31 downto 0);
    rs1_i    : in  std_ulogic_vector(31 downto 0);
    rs2_i    : in  std_ulogic_vector(31 downto 0);@RS3_PORT@
    result_o : out std_ulogic_vector(31 downto 0);
    valid_o  : out std_ulogic
  );
end entity;

architecture neorv32_cpu_alu_cfu_rtl of neorv32_cpu_alu_cfu is

  constant OPCODE_CUSTOM0 : std_ulogic_vector(6 downto 0) := "0001011";
  constant FUNCT7_XPHS    : std_ulogic_vector(6 downto 0) := "0000010";

  signal legal, start : std_ulogic;

begin

  legal <= '1' when (inst_i(6 downto 0) = OPCODE_CUSTOM0) and
                    (inst_i(31 downto 25) = FUNCT7_XPHS) and
                    (inst_i(14) = '0') else '0';
  start <= start_i and legal;

  core: entity work.xphasor_core
  generic map (
    NS  => 80,   -- samples per nominal cycle: 4800 Hz at 60 Hz, 4000 Hz at 50 Hz
    NCH => 8     -- channels (e.g. 3 voltages, 3 currents, neutral, spare)
  )
  port map (
    clk_i    => clk_i,
    rstn_i   => rstn_i,
    start_i  => start,
    op_i     => inst_i(14 downto 12),
    rs1_i    => rs1_i,
    rs2_i    => rs2_i,
    result_o => result_o,
    valid_o  => valid_o
  );

end architecture;
