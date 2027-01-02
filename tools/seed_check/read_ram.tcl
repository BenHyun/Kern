# Copies the RAM of a running ESP32-P4 into files, over its own USB JTAG:
#   openocd -s <scripts> -c "set ESP_FLASH_SIZE 0; set ESP_RTOS none" \
#       -f board/esp32p4-builtin.cfg -f read_ram.tcl -c "read_ram <folder>"
# The chip is only paused: no reset, nothing written to flash or RAM.

set CHUNK 0x40000

# Pages of external RAM that are mapped. Touching others is an error the
# firmware would answer with a restart.
proc psram_runs { } {
    set runs {}
    set start -1
    for {set i 0} {$i <= 1024} {incr i} {
        set valid 0
        if {$i < 1024} {
            mww 0x5008e380 $i
            set valid [expr {([lindex [read_memory 0x5008e37c 32 1] 0] & 0x800) != 0}]
        }
        if {$valid && $start < 0} { set start $i }
        if {!$valid && $start >= 0} {
            lappend runs [expr {0x48000000 + $start * 0x10000}] [expr {($i - $start) * 0x10000}]
            set start -1
        }
    }
    return $runs
}

proc read_ram { folder } {
    global CHUNK
    init
    foreach t [target names] { $t riscv set_mem_access progbuf sysbus abstract }
    halt 2000
    # The upper 256 KB of the internal RAM is the cache in these firmwares.
    set runs [list 0x4ff00000 0x80000 0x30100000 0x2000 0x50108000 0x8000]
    set runs [concat $runs [psram_runs]]
    set total 0
    foreach {base size} $runs { incr total [expr {$size}] }
    echo "TOTAL $total"
    set done 0
    foreach {base size} $runs {
        for {set at 0} {$at < $size} {incr at $CHUNK} {
            # The program makes this file when Stop is pressed.
            if {[file exists stop]} {
                resume
                echo "STOPPED"
                shutdown
                return
            }
            set len [expr {$size - $at < $CHUNK ? $size - $at : $CHUNK}]
            set address [format 0x%08x [expr {$base + $at}]]
            if {[catch {dump_image $folder/$address.bin $address $len} why]} {
                echo "UNREAD $address $len"
            }
            incr done $len
            echo "DONE $done"
        }
    }
    resume
    echo "FINISHED"
    shutdown
}
