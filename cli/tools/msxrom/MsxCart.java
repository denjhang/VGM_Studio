// Seed a raw MSX cartridge ROM for Ghidra: read the standard cart header
// ("AB" at offset 0, then INIT/STATEMENT/DEVICE pointers) and drive recursive
// descent disassembly from each entry point.
//
// Why: Ghidra's auto-analysis finds nothing in a headerless raw binary, so the
// default import ends with functionCount = 0 and every decompile is a 3-line stub.
// Usage: MsxCart.java [extraAddr ...]
//   e.g. MsxCart.java 44fc 5186 52c7
//@category MSX

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.SourceType;
import ghidra.app.cmd.function.CreateFunctionCmd;

public class MsxCart extends GhidraScript {

    private long readLe16(Address a) throws Exception {
        Memory mem = currentProgram.getMemory();
        int lo = mem.getByte(a) & 0xff;
        int hi = mem.getByte(a.add(1)) & 0xff;
        return (hi << 8) | lo;
    }

    private String seed(long va, String name) {
        Address a = toAddr(va);
        if (!currentProgram.getMemory().contains(a)) {
            return "SKIP " + name + " @" + Long.toHexString(va) + " (not mapped)";
        }
        if (va < 0x8000 || va >= 0xC000) {
            // ROM page is readable but must not already hold code from a data byte
        }
        try {
            // recursive descent; followFlow=true walks JR/JP/CALL/DJNZ
            disassemble(a);
        } catch (Exception e) {
            return "DISASM-FAIL " + name + " @" + Long.toHexString(va) + " " + e;
        }
        Function f = getFunctionAt(a);
        if (f == null) {
            try {
                CreateFunctionCmd cmd = new CreateFunctionCmd(a);
                cmd.applyTo(currentProgram, monitor);
                f = getFunctionAt(a);
            } catch (Exception e) {
                // ignore; still record the address
            }
        }
        if (f != null) {
            try {
                f.setName(name, SourceType.USER_DEFINED);
            } catch (Exception e) {
                // duplicate name; harmless
            }
        }
        return "SEED " + name + " @" + Long.toHexString(va)
                + (f != null ? " (function created)" : " (no function)");
    }

    @Override
    public void run() throws Exception {
        Address min = currentProgram.getMinAddress();
        long base = min.getOffset();
        println("cart base = 0x" + Long.toHexString(base)
                + "  size = 0x" + Long.toHexString(currentProgram.getMaxAddress().getOffset() - base + 1));

        String[] args = getScriptArgs();
        if (args.length > 0) {
            for (String s : args) {
                long va = Long.parseLong(s.replace("0x", ""), 16);
                println(seed(va, "sub_" + Long.toHexString(va)));
            }
            return;
        }

        // standard MSX cartridge header (only valid when the ROM is at 0x4000)
        Memory mem = currentProgram.getMemory();
        int id0 = mem.getByte(toAddr(base)) & 0xff;
        int id1 = mem.getByte(toAddr(base + 1)) & 0xff;
        println("cart id bytes = " + Integer.toHexString(id0) + " " + Integer.toHexString(id1)
                + (id0 == 0x41 && id1 == 0x42 ? "  ('AB' = MSX cartridge)" : "  (not 'AB')"));

        long init = readLe16(toAddr(base + 2));
        long stmt = readLe16(toAddr(base + 4));
        long dev  = readLe16(toAddr(base + 6));
        println("header: INIT=0x" + Long.toHexString(init)
                + " STATEMENT=0x" + Long.toHexString(stmt)
                + " DEVICE=0x" + Long.toHexString(dev));

        println(seed(init, "cart_INIT"));
        println(seed(stmt, "cart_STATEMENT"));
        println(seed(dev,  "cart_DEVICE"));

        // H.TIMI hook target and the standard MSX inter-slot call vectors land here
        // often enough to be worth seeding when they are inside the ROM.
        println(seed(0x0038, "bios_H_TIMI"));
    }
}
