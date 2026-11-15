// Decompile a list of functions by entry address and dump C + callers/callees.
// Usage (headless):
//   -postScript DecompAt.java <outDir> <hexaddr>[:<name>] [<hexaddr>...]
//@category Symbian

import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class DecompAt extends GhidraScript {

    private DecompInterface ifc;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            println("usage: DecompAt <outDir> <hexaddr>[:name] ...");
            return;
        }
        File outDir = new File(args[0]);
        outDir.mkdirs();

        ifc = new DecompInterface();
        DecompileOptions opts = new DecompileOptions();
        ifc.setOptions(opts);
        ifc.toggleCCode(true);
        ifc.toggleSyntaxTree(true);
        ifc.setSimplificationStyle("decompile");
        if (!ifc.openProgram(currentProgram)) {
            println("decompiler failed to open program");
            return;
        }

        FunctionManager fm = currentProgram.getFunctionManager();
        StringBuilder idx = new StringBuilder();

        for (int i = 1; i < args.length; i++) {
            String spec = args[i];
            String label = null;
            String hex = spec;
            int colon = spec.indexOf(':');
            if (colon >= 0) {
                hex = spec.substring(0, colon);
                label = spec.substring(colon + 1);
            }
            long off = Long.parseLong(hex.replace("0x", ""), 16);
            Memory mem = currentProgram.getMemory();
            long base = currentProgram.getImageBase().getOffset();
            Address a = currentProgram.getAddressFactory()
                    .getDefaultAddressSpace().getAddress(off);
            if (!mem.contains(a) && mem.contains(
                    currentProgram.getAddressFactory().getDefaultAddressSpace()
                            .getAddress(base + off))) {
                // Callers pass PE RVAs (re_dis.py convention); Ghidra works in VAs.
                off = base + off;
                a = currentProgram.getAddressFactory()
                        .getDefaultAddressSpace().getAddress(off);
            }

            Function f = fm.getFunctionContaining(a);
            if (f == null) {
                // create one: defined start is often missing in Symbian binaries
                try {
                    f = createFunction(a, null);
                } catch (Exception e) {
                    println("no function at " + hex + ": " + e);
                    continue;
                }
            }
            if (f == null) {
                println("no function at " + hex);
                continue;
            }

            DecompileResults res = ifc.decompileFunction(f, 90, monitor);
            String name = (label != null ? label : f.getName());
            File out = new File(outDir, String.format("%06x_%s.c", off, sanitize(name)));
            PrintWriter pw = new PrintWriter(new OutputStreamWriter(
                    new FileOutputStream(out), "UTF-8"));
            pw.println("// " + currentProgram.getName()
                    + "  entry=" + Long.toHexString(off)
                    + "  ghidraName=" + f.getName());
            pw.println("// body=" + f.getBody().getMinAddress()
                    + " .. " + f.getBody().getMaxAddress());
            pw.println();

            pw.println("// ---- callers ----");
            for (Function c : f.getCallingFunctions(monitor)) {
                pw.println("//   " + c.getName() + " @ " + c.getEntryPoint());
            }
            pw.println("// ---- callees ----");
            for (Function c : f.getCalledFunctions(monitor)) {
                pw.println("//   " + c.getName() + " @ " + c.getEntryPoint());
            }
            pw.println();
            pw.println(res.getDecompiledFunction() != null
                    ? res.getDecompiledFunction().getC()
                    : "// DECOMPILE FAILED: " + res.getErrorMessage());
            pw.close();

            // also dump raw listing of the same function
            File lst = new File(outDir, String.format("%06x_%s.asm", off, sanitize(name)));
            PrintWriter lw = new PrintWriter(new OutputStreamWriter(
                    new FileOutputStream(lst), "UTF-8"));
            Listing lsting = currentProgram.getListing();
            InstructionIterator it = lsting.getInstructions(f.getBody(), true);
            while (it.hasNext()) {
                Instruction ins = it.next();
                lw.println(ins.getAddress() + ": " + ins.toString());
            }
            lw.close();

            idx.append(out.getName()).append("  <- ").append(f.getName())
               .append("\n");
            println("wrote " + out.getPath());
        }

        File index = new File(outDir, "_index.txt");
        PrintWriter iw = new PrintWriter(new OutputStreamWriter(
                new FileOutputStream(index, true), "UTF-8"));
        iw.println("=== run " + new Date() + " ===");
        iw.print(idx);
        iw.close();
    }

    private String sanitize(String s) {
        return s.replaceAll("[^A-Za-z0-9_.]", "_");
    }
}
