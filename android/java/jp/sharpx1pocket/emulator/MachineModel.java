package jp.sharpx1pocket.emulator;

enum MachineModel {
    X1CK(0, "x1ck", "X1Ck (CZ-804C)", "IPLROM.x1", 4096, 200),
    TURBO30(1, "turbo30", "X1 turbo model 30 (CZ-852C)", "IPLROM.x1t", 32768, 400);

    final int nativeId, iplBytes, maxHeight;
    final String id, label, iplName;

    MachineModel(int nativeId, String id, String label, String iplName, int iplBytes, int maxHeight) {
        this.nativeId = nativeId;
        this.id = id;
        this.label = label;
        this.iplName = iplName;
        this.iplBytes = iplBytes;
        this.maxHeight = maxHeight;
    }

    static MachineModel fromId(String id) {
        return TURBO30.id.equals(id) ? TURBO30 : X1CK;
    }

    // Keep the ROM selection saved by the first Android release.
    String romPreference() { return this == X1CK ? "rom" : "rom." + id; }

    // Preserve the existing turbo drive 1 selection.
    String drive1Preference() { return this == X1CK ? "disk1." + id : "disk1"; }

    @Override public String toString() { return label; }
}
