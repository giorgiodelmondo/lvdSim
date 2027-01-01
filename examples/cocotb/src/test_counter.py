import cocotb
from cocotb.clock import Clock
from cocotb.triggers import ClockCycles, FallingEdge


async def start(dut):
    dut.rst.value = 1
    dut.en.value = 0
    Clock(dut.clk, 10, unit="ns").start()
    await ClockCycles(dut.clk, 2)
    await FallingEdge(dut.clk)
    dut.rst.value = 0


@cocotb.test()
async def counts_while_enabled(dut):
    await start(dut)
    dut.en.value = 1
    for n in range(20):
        assert dut.q.value.to_unsigned() == n % 2 ** int(dut.WIDTH.value)
        await FallingEdge(dut.clk)
    dut.en.value = 0
    await ClockCycles(dut.clk, 5)
    await FallingEdge(dut.clk)
    assert dut.q.value.to_unsigned() == 20 % 2 ** int(dut.WIDTH.value)


@cocotb.test()
async def wraps_around(dut):
    await start(dut)
    dut.en.value = 1
    await ClockCycles(dut.clk, 2 ** int(dut.WIDTH.value))
    await FallingEdge(dut.clk)
    assert dut.q.value.to_unsigned() == 0
