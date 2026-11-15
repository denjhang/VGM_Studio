// List callers (via Ghidra's reference manager + function graph) of each
// given RVA, plus the decompiled body of the callers' own callers one level up.
// Usage: -postScript Callers.java <hexaddr> [more...]
//@category Symbian

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;

public class Callers extends GhidraScript {
    @Override
    public void run() throws Exception {
        long base = currentProgram.getImageBase().getOffset();
        FunctionManager fm = currentProgram.getFunctionManager();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        for (String arg : getScriptArgs()) {
            long off = Long.parseLong(arg.replace("0x", ""), 16);
            Address a = sp.getAddress(base + off);
            Function f = fm.getFunctionContaining(a);
            println("=== " + arg + " -> " + (f == null ? "??" : f.getName()));
            if (f == null) continue;
            for (Function c : f.getCallingFunctions(monitor)) {
                println("    caller " + c.getName() + " @ "
                        + Long.toHexString(c.getEntryPoint().getOffset() - base));
                for (Function cc : c.getCallingFunctions(monitor)) {
                    println("        <- " + cc.getName() + " @ "
                            + Long.toHexString(cc.getEntryPoint().getOffset() - base));
                }
            }
        }
    }
}
