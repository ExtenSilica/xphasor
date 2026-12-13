-- ================================================================================ --
-- Xphasor - synchrophasor (PMU) front-end instructions, portable core               --
-- -------------------------------------------------------------------------------- --
-- Per channel and sample, phs.push updates the one-cycle modulated sliding DFT     --
--   S1 += (x - x[n-NS]) * T[m]          (exact in integers: no recursive drift)    --
-- and adds S1 into two gated window accumulators A and B. A window of NS samples   --
-- of S1 is the 2-cycle triangular filter of the IEC/IEEE 60255-118-1 P-class       --
-- reference model; A + B with B a quarter cycle earlier cancels the 2*f0 ripple.   --
-- Semantics: docs/spec.md, golden model: tests/xphasor_ref.py.                     --
--                                                                                  --
-- Ports: start_i one cycle, op_i = funct3, rs1_i/rs2_i operands; result_o is valid --
-- when valid_o = '1' (one cycle), 5 cycles after start for every operation.        --
-- Memories: delay line NCH*2^ceil(log2 NS) x 16 bit, accumulators NCH x 288 bit,   --
-- twiddle ROM NS x 32 bit (computed at elaboration with ieee.math_real).           --
--                                                                                  --
-- Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0                  --
-- ================================================================================ --

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.math_real.all;

entity xphasor_core is
  generic (
    NS  : natural range 2 to 256 := 80;  -- samples per nominal cycle (window length)
    NCH : natural range 1 to 16  := 8    -- channels, power of two
  );
  port (
    clk_i    : in  std_ulogic;
    rstn_i   : in  std_ulogic;
    start_i  : in  std_ulogic;
    op_i     : in  std_ulogic_vector(2 downto 0);   -- 0 push, 1 tick, 2 rd, 3 sync
    rs1_i    : in  std_ulogic_vector(31 downto 0);
    rs2_i    : in  std_ulogic_vector(31 downto 0);
    result_o : out std_ulogic_vector(31 downto 0);
    valid_o  : out std_ulogic
  );
end entity;

architecture xphasor_core_rtl of xphasor_core is

  function clog2(n : natural) return natural is
    variable r : natural := 0;
  begin
    while (2 ** r) < n loop r := r + 1; end loop;
    return r;
  end function;

  constant MB : natural := clog2(NS);   -- phase index bits
  constant CB : natural := clog2(NCH);  -- channel bits

  -- twiddle ROM: T[m] = rnd(32767 cos), rnd(-32767 sin); math_real round = half away from zero
  type tw_t is array (0 to NS - 1) of std_ulogic_vector(31 downto 0);
  function mk_tw return tw_t is
    variable t : tw_t;
    variable a : real;
  begin
    for m in 0 to NS - 1 loop
      a := 2.0 * MATH_PI * real(m) / real(NS);
      t(m) := std_ulogic_vector(to_signed(integer(round(32767.0 * cos(a))), 16)) &
              std_ulogic_vector(to_signed(integer(round(-32767.0 * sin(a))), 16));
    end loop;
    return t;
  end function;
  constant TW : tw_t := mk_tw;

  type ring_t is array (0 to NCH * (2 ** MB) - 1) of std_ulogic_vector(15 downto 0);
  type acc_t  is array (0 to NCH - 1) of std_ulogic_vector(287 downto 0);
  signal ring : ring_t;
  signal accm : acc_t;

  -- control state
  signal m_r    : unsigned(MB - 1 downto 0);
  signal fill_r : unsigned(MB downto 0);              -- 0..NS
  signal ga_r, gb_r : std_ulogic;
  signal zs1, za, zb : std_ulogic_vector(NCH - 1 downto 0);  -- lazy clear: stored value reads as 0

  -- operation registers (one operation in flight)
  signal p : std_ulogic_vector(4 downto 1);           -- pipeline stage markers
  signal op_r   : std_ulogic_vector(2 downto 0);
  signal rs1_r  : std_ulogic_vector(31 downto 0);
  signal ch_r   : natural range 0 to NCH - 1;
  signal mo_r   : unsigned(MB - 1 downto 0);          -- phase index used by this push
  signal full_r : std_ulogic;                         -- fill = NS at issue
  signal ring_q : std_ulogic_vector(15 downto 0);
  signal acc_q  : std_ulogic_vector(287 downto 0);
  signal tw_q   : std_ulogic_vector(31 downto 0);
  signal tw_r   : std_ulogic_vector(31 downto 0);   -- registered twiddle: ROM output -> DSP path
  signal old_r  : signed(15 downto 0);
  signal d_r    : signed(16 downto 0);
  signal s1r, s1i, ar, ai, br, bi : signed(47 downto 0);
  signal prr, pri : signed(32 downto 0);
  signal an_r, an_i, bn_r, bn_i : signed(47 downto 0);   -- window sums written back at E4
  signal res_r  : std_ulogic_vector(31 downto 0);
  signal valid_r : std_ulogic;

  function chan(v : std_ulogic_vector(31 downto 0)) return natural is
  begin
    if CB = 0 then return 0; end if;
    return to_integer(unsigned(v(CB - 1 downto 0)));
  end function;

  function fld(w : std_ulogic_vector(287 downto 0); k : natural; z : std_ulogic) return signed is
  begin
    if z = '1' then return to_signed(0, 48); end if;
    return signed(w(48 * k + 47 downto 48 * k));
  end function;

begin

  -- memories: synchronous read at issue, write in the pipeline ---------------------
  ring_mem: process(clk_i)
  begin
    if rising_edge(clk_i) then
      if (p(1) = '1') and (op_r = "000") then
        ring(ch_r * (2 ** MB) + to_integer(mo_r)) <= rs1_r(15 downto 0);
      end if;
      ring_q <= ring(chan(rs2_i) * (2 ** MB) + to_integer(m_r));
    end if;
  end process;

  acc_mem: process(clk_i)
  begin
    if rising_edge(clk_i) then
      if (p(4) = '1') and (op_r = "000") then
        accm(ch_r) <= std_ulogic_vector(bn_i & bn_r & an_i & an_r & s1i & s1r);
      end if;
      acc_q <= accm(chan(rs2_i));
    end if;
  end process;

  tw_rom: process(clk_i)
  begin
    if rising_edge(clk_i) then
      tw_q <= TW(to_integer(m_r));
    end if;
  end process;

  -- control and datapath ------------------------------------------------------------
  ctrl: process(rstn_i, clk_i)
    variable s1n_r, s1n_i : signed(47 downto 0);
    variable sel : std_ulogic_vector(47 downto 0);
    variable which : natural range 0 to 3;
  begin
    if rstn_i = '0' then
      m_r <= (others => '0'); fill_r <= (others => '0');
      ga_r <= '0'; gb_r <= '0';
      zs1 <= (others => '1'); za <= (others => '1'); zb <= (others => '1');
      p <= (others => '0'); valid_r <= '0';
      op_r <= (others => '0'); rs1_r <= (others => '0'); ch_r <= 0; mo_r <= (others => '0');
      full_r <= '0'; old_r <= (others => '0'); d_r <= (others => '0');
      s1r <= (others => '0'); s1i <= (others => '0'); ar <= (others => '0');
      ai <= (others => '0'); br <= (others => '0'); bi <= (others => '0');
      prr <= (others => '0'); pri <= (others => '0'); res_r <= (others => '0'); tw_r <= (others => '0');
    elsif rising_edge(clk_i) then
      p <= p(3 downto 1) & start_i;
      valid_r <= p(4);

      -- E0: issue --------------------------------------------------------------------
      if start_i = '1' then
        op_r <= op_i; rs1_r <= rs1_i; ch_r <= chan(rs2_i); mo_r <= m_r;
        if fill_r = NS then full_r <= '1'; else full_r <= '0'; end if;
        case op_i is
          when "001" =>                                     -- tick
            if m_r = NS - 1 then m_r <= (others => '0'); res_r <= (others => '0');
            else m_r <= m_r + 1; res_r <= std_ulogic_vector(resize(m_r + 1, 32)); end if;
            if fill_r /= NS then fill_r <= fill_r + 1; end if;
            ga_r <= rs1_i(0); gb_r <= rs1_i(1);
            if rs1_i(2) = '1' then za <= (others => '1'); end if;
            if rs1_i(3) = '1' then zb <= (others => '1'); end if;
          when "011" =>                                     -- sync
            res_r <= std_ulogic_vector(resize(m_r, 32));
            if unsigned(rs1_i) < NS then m_r <= resize(unsigned(rs1_i), MB);
            else m_r <= (others => '0'); end if;
            fill_r <= (others => '0'); ga_r <= '0'; gb_r <= '0';
            zs1 <= (others => '1'); za <= (others => '1'); zb <= (others => '1');
          when others => null;
        end case;
      end if;

      -- E1: memory data available --------------------------------------------------------
      if p(1) = '1' then
        tw_r <= tw_q;
        if full_r = '1' then old_r <= signed(ring_q); d_r <= resize(signed(rs1_r(15 downto 0)), 17) - signed(ring_q);
        else old_r <= (others => '0'); d_r <= resize(signed(rs1_r(15 downto 0)), 17); end if;
        s1r <= fld(acc_q, 0, zs1(ch_r)); s1i <= fld(acc_q, 1, zs1(ch_r));
        ar  <= fld(acc_q, 2, za(ch_r));  ai  <= fld(acc_q, 3, za(ch_r));
        br  <= fld(acc_q, 4, zb(ch_r));  bi  <= fld(acc_q, 5, zb(ch_r));
      end if;

      -- E2: products / read select -------------------------------------------------------
      if p(2) = '1' then
        prr <= d_r * signed(tw_r(31 downto 16));
        pri <= d_r * signed(tw_r(15 downto 0));
        if op_r = "000" then
          res_r <= std_ulogic_vector(resize(old_r, 32));
        elsif op_r = "010" then
          which := to_integer(unsigned(rs1_r(2 downto 1)));
          if which = 3 then
            if rs1_r(0) = '1' then
              res_r <= std_ulogic_vector(resize(m_r, 32));
            else
              res_r <= (others => '0');
              res_r(15 downto 0) <= std_ulogic_vector(to_unsigned(NS, 16));
              res_r(23 downto 16) <= std_ulogic_vector(to_unsigned(NCH, 8));
              if fill_r = NS then res_r(31) <= '1'; end if;
            end if;
          else
            case to_integer(unsigned(rs1_r(2 downto 0))) is
              when 0 => sel := std_ulogic_vector(s1r);
              when 1 => sel := std_ulogic_vector(s1i);
              when 2 => sel := std_ulogic_vector(ar);
              when 3 => sel := std_ulogic_vector(ai);
              when 4 => sel := std_ulogic_vector(br);
              when others => sel := std_ulogic_vector(bi);
            end case;
            if rs1_r(3) = '1' then res_r <= std_ulogic_vector(resize(signed(sel(47 downto 32)), 32));
            else res_r <= sel(31 downto 0); end if;
          end if;
        end if;
      end if;

      -- E3: S1 update --------------------------------------------------------------------
      if p(3) = '1' then
        s1r <= s1r + resize(prr, 48);
        s1i <= s1i + resize(pri, 48);
      end if;

      -- E4: write-back of S1 and window sums (acc_mem), clear flags -----------------------------------
      if (p(4) = '1') and (op_r = "000") then
        zs1(ch_r) <= '0'; za(ch_r) <= '0'; zb(ch_r) <= '0';
      end if;
    end if;
  end process;

  an_r <= ar + s1r when ga_r = '1' else ar;
  an_i <= ai + s1i when ga_r = '1' else ai;
  bn_r <= br + s1r when gb_r = '1' else br;
  bn_i <= bi + s1i when gb_r = '1' else bi;

  result_o <= res_r when valid_r = '1' else (others => '0');
  valid_o  <= valid_r;

end architecture;
