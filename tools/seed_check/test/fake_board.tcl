# Stands in for a board: RAM comes from the files in $FAKE, by address.
proc init { } { }
proc halt { args } { }
proc resume { } { echo "RESUMED" }
proc target { args } { return {cpu0 cpu1} }
proc cpu0 { args } { }
proc cpu1 { args } { }
set fake_entry 0
proc mww { address value } {
    global fake_entry
    if {$address != 0x5008e380} { error "wrote $address" }
    set fake_entry $value
}
# External RAM: 2 MB, a gap, 1 MB.
proc read_memory { address width count } {
    global fake_entry
    if {$address != 0x5008e37c} { error "read $address" }
    expr {($fake_entry < 32 || ($fake_entry >= 64 && $fake_entry < 80)) ? 0xc00 | $fake_entry : 0x400}
}
proc dump_image { file address size } {
    global FAKE FAIL
    if {$address eq $FAIL} { error "bus error" }
    set in [open $FAKE/$address.bin rb]
    set out [open $file wb]
    puts -nonewline $out [read $in]
    close $in
    close $out
}
