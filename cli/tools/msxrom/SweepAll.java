// Recover code that flow analysis missed: linear-sweep the whole image, then
// create functions at every direct CALL/JP target the sweep found.
//
// Why this is needed on these ROMs: Ghidra's recursive descent only follows
// what it can reach from the seeds, and BASIC-cartridge firmware is full of
// entry points reached through data-driven dispatch tables (the 0x2891 table
// in SFG05, the token table in YRM104). Those targets are never visited, so
// large regions stay marked as data and every decompile of them is useless.
// The sweep turns "0x6dd2 is 1064 bytes of bytes" into real functions.
//
// Run order matters: sweep AFTER the seed scripts have provided roots, and
// BEFORE the disassembly-only decompile pass is re-run.
//
// Usage: SweepAll.java [minAddrHex] [maxAddrHex]
//@category MSX

import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.*;
import java.util.*;

public class SweepAll extends GhidraScript {

    @Override
    public void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        long min = currentProgram.getMinAddress().getOffset();
        long max = currentProgram.getMaxAddress().getOffset();

        String[] args = getScriptArgs();
        if (args.length >= 1) min = Long.parseLong(args[0].replace("0x", ""), 16);
        if (args.length >= 2) max = Long.parseLong(args[1].replace("0x", ""), 16);

        FunctionManager fm = currentProgram.getFunctionManager();
        Listing listing = currentProgram.getListing();

        // ---- 1. linear sweep ----
        AddressSet range = new AddressSet(toAddr(min), toAddr(max));
        int swept = 0;
        for (long off = min; off <= max; off++) {
            if (monitor.isCancelled()) break;
            Address a = toAddr(off);
            if (listing.getInstructionAt(a) != null) continue;
            if (!mem.contains(a)) continue;
            try {
                if (disassemble(a)) swept++;
            } catch (Exception e) {
                // bad byte; the sweep simply skips it
            }
        }
        println("sweep disassembled " + swept + " new instructions");

        // ---- 2. collect direct branch targets ----
        Set<Long> targets = new TreeSet<>();
        InstructionIterator it = listing.getInstructions(
                new AddressSet(toAddr(min), toAddr(max)), true);        while (it.hasNext()) {
            Instruction ins = it.next();
            String m = ins.getMnemonicString().toUpperCase();
            if (!m.equals("CALL") && !m.equals("JP") && !m.equals("JR")) continue;
            for (Address t : ins.getFlows()) {
                long v = t.getOffset();
                if (v >= min && v <= max) targets.add(v);
            }
        }
        println("sweep found " + targets.size() + " distinct branch targets");

        // ---- 3. create functions ----
        int created = 0, existed = 0, failed = 0;
        for (Long t : targets) {
            Address a = toAddr(t);
            if (!mem.contains(a)) continue;
            if (fm.getFunctionAt(a) != null) { existed++; continue; }
            try {
                if (new CreateFunctionCmd(a).applyTo(currentProgram, monitor)) created++;
                else failed++;
            } catch (Exception e) {
                failed++;
            }
        }
        println("functions created=" + created + " already=" + existed
                + " failed=" + failed + " total=" + fm.getFunctionCount());
    }
}
