// Dump the listing (disassembly) and raw bytes for an address range, marking
// whether each address is claimed by a function and what references it.
//
// Needed because DumpAll only emits decompiled C per function: when Ghidra's
// flow recovery goes wrong (common on Z80 code with inline data and self
// modifying tails) the C is unusable but the listing is still exact.
//
// Usage: DumpRange.java <outFile> <hexStart> <hexEnd>
//@category MSX

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class DumpRange extends GhidraScript {

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) {
            println("usage: DumpRange <outFile> <hexStart> <hexEnd>");
            return;
        }
        File out = new File(args[0]);
        out.getParentFile().mkdirs();
        long start = Long.parseLong(args[1].replace("0x", ""), 16);
        long end = Long.parseLong(args[2].replace("0x", ""), 16);

        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();

        PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(out), "UTF-8"));
        pw.printf("# %s  range 0x%04x..0x%04x%n", currentProgram.getName(), start, end);

        Address a = toAddr(start);
        while (a.getOffset() <= end && mem.contains(a)) {
            Function owner = fm.getFunctionContaining(a);
            String tag = owner != null ? owner.getName() : "-";

            // collect inbound refs to this address
            StringBuilder refs = new StringBuilder();
            ReferenceIterator it = rm.getReferencesTo(a);
            while (it.hasNext()) {
                Reference r = it.next();
                Function rf = fm.getFunctionContaining(r.getFromAddress());
                if (refs.length() > 0) refs.append(",");
                refs.append(r.getFromAddress()).append("(")
                    .append(rf != null ? rf.getName() : "?").append(")");
            }

            Instruction ins = listing.getInstructionAt(a);
            String text = ins != null ? ins.toString() : null;

            if (text != null) {
                pw.printf("%04x  %-34s : %-28s  [%s]%s%n",
                        a.getOffset(), text, tag,
                        refs.length() > 0 ? refs.toString() : "",
                        owner != null && owner.getEntryPoint().equals(a) ? "  <== FUNCTION" : "");
                a = a.add(ins.getLength());
            } else {
                int v = mem.getByte(a) & 0xff;
                pw.printf("%04x  .byte %02X%-27s : %-28s  [%s]%s%n",
                        a.getOffset(), v, "",
                        tag, refs.length() > 0 ? refs.toString() : "",
                        owner != null && owner.getEntryPoint().equals(a) ? "  <== FUNCTION" : "");
                a = a.add(1);
            }
        }
        pw.close();
        println("wrote " + out.getPath());
    }
}
