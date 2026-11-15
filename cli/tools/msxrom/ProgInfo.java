// Report program layout: image base, memory blocks, function count, and
// whether specific offsets exist.
//@category Symbian

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;

public class ProgInfo extends GhidraScript {
    @Override
    public void run() throws Exception {
        println("program = " + currentProgram.getName());
        println("executableFormat = " + currentProgram.getExecutableFormat());
        println("language = " + currentProgram.getLanguageID());
        Memory mem = currentProgram.getMemory();
        println("minAddr = " + currentProgram.getMinAddress()
                + "  maxAddr = " + currentProgram.getMaxAddress());
        for (MemoryBlock b : mem.getBlocks()) {
            println(String.format("block %-12s start=%s end=%s init=%s exec=%s",
                    b.getName(), b.getStart(), b.getEnd(),
                    b.isInitialized(), b.isExecute()));
        }
        FunctionManager fm = currentProgram.getFunctionManager();
        println("functionCount = " + fm.getFunctionCount());
        int n = 0;
        for (Function f : fm.getFunctions(true)) {
            println("  fn " + f.getEntryPoint() + " " + f.getName());
            if (++n > 40) {
                println("  ...");
                break;
            }
        }
        String[] probes = getScriptArgs();
        for (String p : probes) {
            long off = Long.parseLong(p.replace("0x", ""), 16);
            Address a = currentProgram.getAddressFactory()
                    .getDefaultAddressSpace().getAddress(off);
            println("probe " + p + " -> inMemory=" + mem.contains(a)
                    + " fn=" + fm.getFunctionContaining(a));
        }
    }
}
