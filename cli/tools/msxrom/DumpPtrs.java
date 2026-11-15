// Dump a memory range as 32-bit values, annotating any that resolve to a
// function entry point.
// Usage: -postScript DumpPtrs.java <hexStart> <count>
//@category Symbian

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;

public class DumpPtrs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        long start = Long.parseLong(a[0].replace("0x", ""), 16);
        int count = Integer.parseInt(a[1]);
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        for (int i = 0; i < count; i++) {
            Address addr = sp.getAddress(start + i * 4L);
            if (!mem.contains(addr)) {
                println(String.format("%s   ---", addr));
                continue;
            }
            long v = mem.getInt(addr) & 0xffffffffL;
            Address va = sp.getAddress(v);
            String note = "";
            if (mem.contains(va)) {
                Function f = fm.getFunctionAt(va);
                if (f != null) note = "  fn " + f.getName();
                else if (fm.getFunctionContaining(va) != null)
                    note = "  in " + fm.getFunctionContaining(va).getName();
                else {
                    // maybe a string
                    StringBuilder sb = new StringBuilder();
                    try {
                        for (int k = 0; k < 40; k++) {
                            byte b = mem.getByte(va.add(k));
                            if (b < 0x20 || b > 0x7e) break;
                            sb.append((char) (b & 0xff));
                        }
                    } catch (Exception e) { }
                    if (sb.length() >= 4) note = "  str \"" + sb + "\"";
                }
            }
            println(String.format("%s = %08x%s", addr, v, note));
        }
    }
}
