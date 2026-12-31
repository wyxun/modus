/**
 * @file mstorage.h
 * @brief Persistent RAM mirrors backed by MDI Flash.
 * @author MODUS contributors
 * @date 2026-12-31
 */
#ifndef MODUS_MSTORAGE_H
#define MODUS_MSTORAGE_H

#include <stdint.h>
#include "mbase.h"
#include "mdi/legacy/mdi.h"

/** Records up to this size, including the CRC, use local staging. */
#define MSTORAGE_LOCAL_READ_SIZE 64U

/** @brief Copied at Init. Flash and RAM must outlive the object. */
typedef struct {
    mdi_flash_t *ptFlash;           /**< NULL selects the default Flash. */
    uint32_t     wFlashAddr;        /**< Start of an erasable region. */
    uint8_t     *pchStorageStartAddr; /**< RAM including two CRC bytes. */
    uint16_t     hwStorageLength;   /**< Payload length, excluding CRC. */
} mstorage_data_t;

typedef struct {
    const mstorage_data_t *ptStorageObject;
    uint16_t               hwStorageTimeOut; /**< Clock ticks, 0 disables. */
    uint32_t               wId; /**< Zero selects MODUS_STORAGE. */
    uint8_t               *pchReadBuffer; /**< Optional read staging. */
    uint32_t               wReadBufferSize; /**< Staging capacity in bytes. */
} mstorage_cfg_t;

typedef struct {
    modus_base_t    tBase;
    mstorage_data_t tStorageObject;
    uint8_t        *pchReadBuffer;
    uint32_t        wTimer;
    uint16_t        hwStorageTimeOut;
    uint16_t        hwLastCrc;
    int32_t         nLastError; /**< Last foreground operation status. */
    bool            bAutoSaveSuspended; /**< Reset pending reboot. */
    bool            bRetrySave; /**< Flash may have been erased. */
    bool            bLockFailed; /**< Explicit recovery required. */
} mstorage_t;

/**
 * @brief Restore valid data and register one independent storage instance.
 * @param wObjectAddr Address of a persistent mstorage_t.
 * @param wObjectCfgAddr Address of a read-only mstorage_cfg_t.
 * @return MODUS_SUCCESS, MODUS_EINVAL for invalid descriptors, MODUS_ENODEV
 * for missing Flash, MODUS_EFAIL on read failure, or a registration error.
 * @note Use distinct RAM and erase regions per instance. Supply all five
 * Flash operations. Read and Write return zero, a complete byte count,
 * or a negative error. Keep the device and buffers valid after Init.
 * Records exceeding MSTORAGE_LOCAL_READ_SIZE, including the two CRC bytes,
 * require pchReadBuffer with wReadBufferSize at least hwStorageLength + 2.
 * The staging range must not overlap the RAM mirror. For smaller records
 * omit both fields. RAM is updated only after validating the staged read.
 * Blank Flash keeps RAM defaults and queues the first save. A CRC mismatch
 * keeps RAM and sets nLastError to MODUS_EIO without aborting startup.
 *
 * Since V0.7, N nonzero timeout ticks request a foreground CRC check every
 * N Clock calls. V0.6 waited one extra tick. Zero disables automatic saves.
 * Failed saves retry at the next enabled check if relocking succeeded.
 * Share a single mdi_flash_t for records on the same controller. A failed
 * lock blocks all records on that descriptor, including initial saves.
 * Only an explicit Event_Storage or Event_ResetDefault can relock it.
 * Each record retains its last error until its next I/O operation.
 * Reset wins over coalesced requests and suppresses automatic saves until
 * reboot or a successful explicit Event_Storage.
 */
int mstorage_Init(uintptr_t wObjectAddr, uintptr_t wObjectCfgAddr);

/**
 * @brief Bind the default for future storage instances during modus_Init.
 * @param ptFlash Pointer to a persistent mdi_flash_t, or NULL to clear.
 * @return None.
 */
void mstorage_SetDefaultFlash(void *ptFlash);

#endif  /* MODUS_MSTORAGE_H */
