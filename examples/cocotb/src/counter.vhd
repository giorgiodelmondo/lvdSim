library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity counter is
    generic ( WIDTH : positive := 8 );
    port ( clk, rst, en : in std_logic;
           q : out unsigned(WIDTH - 1 downto 0) );
end entity;

architecture rtl of counter is
    signal count : unsigned(WIDTH - 1 downto 0) := (others => '0');
begin
    process (clk) is
    begin
        if rising_edge(clk) then
            if rst = '1' then
                count <= (others => '0');
            elsif en = '1' then
                count <= count + 1;
            end if;
        end if;
    end process;
    q <= count;
end architecture;
