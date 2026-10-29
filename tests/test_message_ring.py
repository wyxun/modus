"""Compile the production message-ring functions with real public types.
Usage: python tests/test_message_ring.py [host C compiler]
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which('gcc')
if not compiler:
    raise SystemExit('Pass a host C compiler path as the first argument')
environment = os.environ.copy()
environment['PATH'] = str(Path(compiler).resolve().parent) + os.pathsep + environment.get('PATH', '')
source = (root / 'src/mbase.c').read_text()
start = source.index('/** @brief Validate message storage')
end = source.index('/**\n * Function: mbase_ShareMemInit', start)
# Isolate the actual production functions from logging/platform dependencies.
unit = '#include <assert.h>\n#include <string.h>\n#include "mbase.h"\n'
unit += 'static mlist_t tListObject;\n' + source[start:end]
unit += r'''
int main(void)
{
    uint8_t storage[17] = {0}, saved[17], output[32], a[32], b[32];
    modus_base_t base = {0};
    mlist_item_t item = {0};
    for (unsigned i = 0; i < sizeof(a); ++i) {
        a[i] = (uint8_t)i; b[i] = (uint8_t)(255U-i);
    }
    tListObject.tListEnd.ptPrevious = &item;
    item.ptPrevious = &tListObject.tListEnd;
    item.wItemValue = 7; item.pvOwner = &base;
    assert(mbase_MessagePostToRing(0, a, 1) == MODUS_EINVAL);
    assert(mbase_MessagePostToRing(8, a, 1) == MODUS_ENODEV);
    assert(mbase_MessagePostToRing(7, a, 1) == MODUS_ENXIO);
    assert(base.wEvent == 0);
    base.tRingBuffer.buffer = storage;
    base.tRingBuffer.hwBufferSize = sizeof(storage);
    assert(mbase_MessagePostToRing(7, a, 65535) == MODUS_EMAX);
    assert(mbase_MessagePendFromRing(&base, output, 32) == 0);
    /* Exercise every starting cursor, including a split header. */
    for (unsigned cursor = 0; cursor < sizeof(storage); ++cursor) {
        base.tRingBuffer.hwReadIndex = (uint16_t)cursor;
        base.tRingBuffer.hwWriteIndex = (uint16_t)cursor;
        base.wEvent = 0;
        assert(mbase_MessagePostToRing(7, a, 5) == 0);
        assert(base.wEvent & Modus_Event_Transition);
        assert(mbase_MessagePostToRing(7, b, 7) == 0);
        memcpy(saved, storage, sizeof(storage));
        object_ring_buffer_t before = base.tRingBuffer;
        base.wEvent = 0;
        assert(mbase_MessagePostToRing(7, a, 1) == MODUS_EAGAIN);
        assert(base.wEvent == 0);
        assert(memcmp(saved, storage, sizeof(storage)) == 0);
        assert(base.tRingBuffer.hwReadIndex == before.hwReadIndex);
        assert(base.tRingBuffer.hwWriteIndex == before.hwWriteIndex);
        memset(output, 0xAA, sizeof(output));
        assert(mbase_MessagePendFromRing(&base, output, 4) == MODUS_EMAX);
        assert(output[0] == 0xAA);
        assert(base.tRingBuffer.hwReadIndex == before.hwReadIndex);
        assert(mbase_MessagePendFromRing(&base, output, 32) == 5);
        assert(memcmp(output, a, 5) == 0);
        assert(mbase_MessagePendFromRing(&base, output, 32) == 7);
        assert(memcmp(output, b, 7) == 0);
        assert(mbase_MessagePendFromRing(&base, output, 32) == 0);
        assert(mbase_MessagePostToRing(7, a, 14) == 0);
        assert(mbase_MessagePendFromRing(&base, output, 32) == 14);
        assert(memcmp(output, a, 14) == 0);
    }
    base.tRingBuffer.hwReadIndex = 0;
    base.tRingBuffer.hwWriteIndex = 1;
    assert(mbase_MessagePendFromRing(&base, output, 32) == MODUS_EIO);
    assert(base.tRingBuffer.hwReadIndex == 0);
    base.tRingBuffer.hwWriteIndex = 3;
    storage[0] = 20; storage[1] = 0;
    assert(mbase_MessagePendFromRing(&base, output, 32) == MODUS_EIO);
    assert(base.tRingBuffer.hwReadIndex == 0);
    base.tRingBuffer.hwReadIndex = 17;
    assert(mbase_MessagePostToRing(7, a, 1) == MODUS_EIO);
    /* A length above 255 verifies both header bytes and wide arithmetic. */
    uint8_t large[303] = {0}, payload[300], received[300];
    memset(payload, 0x5A, sizeof(payload));
    base.tRingBuffer = (object_ring_buffer_t){large, 302, 302, 303};
    assert(mbase_MessagePostToRing(7, payload, 300) == 0);
    assert(mbase_MessagePendFromRing(&base, received, 300) == 300);
    assert(memcmp(payload, received, 300) == 0);
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='modus-message-ring-') as directory:
    cfile = Path(directory) / 'test.c'
    binary = Path(directory) / 'test.exe'
    cfile.write_text(unit)
    subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-I', str(root / 'src'), str(cfile), '-o', str(binary)],
                   check=True, env=environment)
    subprocess.run([str(binary)], check=True, env=environment)
print('Message ring boundary and preservation checks passed')
