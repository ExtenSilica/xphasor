-- Xphasor unit testbench. Drives the golden-model vectors (tests/gen_vectors.py) and checks
-- every result and the 5-cycle latency.
--   SMALL = false: NEORV32 drop-in (adapter + core, NS = 80, NCH = 8), plus reserved
--                  encodings that must never complete and must not change the state.
--   SMALL = true : xphasor_core directly with NS = 15, NCH = 4 (other generics).
-- Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.xphasor_vectors_pkg.all;

entity xphasor_cfu_tb is
  generic (SMALL : boolean := false);
end entity;

architecture tb of xphasor_cfu_tb is
  signal clk    : std_ulogic := '0';
  signal rstn   : std_ulogic := '0';
  signal start  : std_ulogic := '0';
  signal inst   : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs1    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs2    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs3    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal result : std_ulogic_vector(31 downto 0);
  signal valid  : std_ulogic;
  signal done   : boolean := false;

  function insn(f7 : std_ulogic_vector(6 downto 0); f3 : std_ulogic_vector(2 downto 0);
                opc : std_ulogic_vector(6 downto 0)) return std_ulogic_vector is
  begin  -- rd = x10, rs1 = x11, rs2 = x12
    return f7 & "01100" & "01011" & f3 & "01010" & opc;
  end function;

  function pick return vec_array_t is
  begin
    if SMALL then return VEC_SMALL; end if;
    return VEC_DEFAULT;
  end function;
  constant VEC : vec_array_t := pick;
begin
  clk <= not clk after 5 ns when not done;

  g_dropin: if not SMALL generate
    dut: entity work.neorv32_cpu_alu_cfu
    port map (clk_i => clk, rstn_i => rstn, start_i => start, inst_i => inst,
              rs1_i => rs1, rs2_i => rs2, rs3_i => rs3, result_o => result, valid_o => valid);
  end generate;
  g_core: if SMALL generate
    dut: entity work.xphasor_core
    generic map (NS => 15, NCH => 4)
    port map (clk_i => clk, rstn_i => rstn, start_i => start, op_i => inst(14 downto 12),
              rs1_i => rs1, rs2_i => rs2, result_o => result, valid_o => valid);
  end generate;

  stim: process
    variable errors, lat : natural := 0;
    procedure issue(i : std_ulogic_vector(31 downto 0); a, b : std_ulogic_vector(31 downto 0)) is
    begin
      inst <= i; rs1 <= a; rs2 <= b; start <= '1';
      wait until rising_edge(clk);
      start <= '0';
      wait for 1 ns;
    end procedure;
    procedure tick is
    begin
      wait until rising_edge(clk);
      wait for 1 ns;
    end procedure;
    procedure run(i : std_ulogic_vector(31 downto 0); a, b, expect : std_ulogic_vector(31 downto 0); tag : string) is
    begin
      issue(i, a, b);
      lat := 1;
      while valid /= '1' loop
        tick;
        lat := lat + 1;
        assert lat < 20 report "timeout: " & tag severity failure;
      end loop;
      if lat /= 5 then
        report tag & ": latency " & integer'image(lat) severity error;
        errors := errors + 1;
      end if;
      if result /= expect then
        report tag & ": got " & to_hstring(result) & " expected " & to_hstring(expect) severity error;
        errors := errors + 1;
      end if;
      tick;
      if valid /= '0' then
        report "valid held for more than one cycle" severity error;
        errors := errors + 1;
      end if;
    end procedure;
  begin
    rstn <= '0';
    wait for 23 ns;
    rstn <= '1';
    wait until rising_edge(clk);

    for n in VEC'range loop
      run(insn("0000010", VEC(n).op, "0001011"), VEC(n).rs1, VEC(n).rs2, VEC(n).rd, "vector " & integer'image(n));
    end loop;

    if not SMALL then
      -- reserved encodings: funct3 = 1xx, other funct7, CUSTOM-1 -> never complete, no side effect
      for k in 0 to 5 loop
        case k is
          when 0 => issue(insn("0000010", "100", "0001011"), x"00000000", x"00000000");
          when 1 => issue(insn("0000010", "111", "0001011"), x"00000000", x"00000000");
          when 2 => issue(insn("0000001", "001", "0001011"), x"00000003", x"00000000");  -- tick w/ Xsatlink funct7
          when 3 => issue(insn("1000010", "011", "0001011"), x"00000005", x"00000000");  -- sync w/ other funct7
          when 4 => issue(insn("0000010", "001", "0101011"), x"00000003", x"00000000");  -- tick on CUSTOM-1
          when others => issue(insn("0000010", "011", "0101011"), x"00000009", x"00000000");  -- sync on CUSTOM-1
        end case;
        for c in 1 to 20 loop
          if valid = '1' then
            report "reserved encoding " & integer'image(k) & " completed" severity error;
            errors := errors + 1;
          end if;
          tick;
        end loop;
      end loop;
      -- the phase index and info word must be unchanged (last two vectors read them)
      run(insn("0000010", "010", "0001011"), x"00000006", x"00000000", VEC(VEC'high - 1).rd, "info after reserved");
      run(insn("0000010", "010", "0001011"), x"00000007", x"00000000", VEC(VEC'high).rd, "m after reserved");
    end if;

    if errors = 0 then
      if SMALL then
        report "XPHASOR TB PASS (core NS=15 NCH=4): " & integer'image(VEC'length) & " vectors, latency 5" severity note;
      else
        report "XPHASOR TB PASS (drop-in NS=80 NCH=8): " & integer'image(VEC'length) & " vectors, latency 5, 6 reserved encodings rejected" severity note;
      end if;
    else
      report "XPHASOR TB FAIL: " & integer'image(errors) & " errors" severity failure;
    end if;
    done <= true;
    wait;
  end process;
end architecture;
