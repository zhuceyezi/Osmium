package com.osmium.osmium_mobile

import java.io.File
import java.io.RandomAccessFile
import java.io.DataInputStream

// OSD1: big-endian signed lengths. Negative = literal, positive = copy at next offset.
internal fun applyDelta(base: File, patch: File, target: File, size: Int, check: () -> Unit) {
    val buffer = ByteArray(65536)
    RandomAccessFile(base, "r").use { old ->
        DataInputStream(patch.inputStream().buffered()).use { input ->
            target.outputStream().buffered().use { output ->
                require(input.readInt() == 0x4f534431)
                var remaining = size
                var records = 0
                while (remaining > 0) {
                    val length = input.readInt()
                    var count = kotlin.math.abs(length)
                    require(++records <= 100000 && count in 1..remaining)
                    remaining -= count
                    if (length > 0) old.seek(input.readInt().toLong())
                    while (count > 0) {
                        check()
                        val n = minOf(buffer.size, count)
                        if (length > 0) old.readFully(buffer, 0, n) else input.readFully(buffer, 0, n)
                        output.write(buffer, 0, n)
                        count -= n
                    }
                }
                require(input.read() == -1)
            }
        }
    }
}
