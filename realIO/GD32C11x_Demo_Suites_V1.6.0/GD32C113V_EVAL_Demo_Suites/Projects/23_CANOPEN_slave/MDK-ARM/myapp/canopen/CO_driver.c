/*
 * CANopenNode v4 底层驱动（适配 GD32C113 bsp_can 双路 CAN0/CAN1，App 与 Bootloader 共用）
 *
 *   发送：同时向 CAN0/CAN1 发送 11 位标准帧；未接入总线的一路邮箱满不会阻塞另一路。
 *   接收：任务/主循环从 bsp_can_recv 取出帧后调用 co_driver_receive() 做软件过滤并分发。
 */
#include "301/CO_driver.h"

#include <string.h>
#include "bsp_can.h"
#include "systick.h"

static uint64_t s_last_tx_us;

uint64_t co_driver_last_tx_us(void)
{
    return s_last_tx_us;
}

void CO_CANsetConfigurationMode(void *CANptr)
{
    (void)CANptr;
}

void CO_CANsetNormalMode(CO_CANmodule_t *CANmodule)
{
    if (CANmodule != NULL)
    {
        CANmodule->CANnormal = true;
    }
}

CO_ReturnError_t CO_CANmodule_init(CO_CANmodule_t *CANmodule, void *CANptr, CO_CANrx_t rxArray[], uint16_t rxSize,
                                   CO_CANtx_t txArray[], uint16_t txSize, uint16_t CANbitRate)
{
    uint16_t i;
    (void)CANbitRate;
    if ((CANmodule == NULL) || (rxArray == NULL) || (txArray == NULL))
    {
        return CO_ERROR_ILLEGAL_ARGUMENT;
    }
    CANmodule->CANptr = CANptr;
    CANmodule->rxArray = rxArray;
    CANmodule->rxSize = rxSize;
    CANmodule->txArray = txArray;
    CANmodule->txSize = txSize;
    CANmodule->CANerrorStatus = 0U;
    CANmodule->CANnormal = false;
    CANmodule->useCANrxFilters = false;
    CANmodule->bufferInhibitFlag = false;
    CANmodule->firstCANtxMessage = true;
    CANmodule->CANtxCount = 0U;
    CANmodule->errOld = 0U;
    for (i = 0U; i < rxSize; i++)
    {
        rxArray[i].ident = 0U;
        rxArray[i].mask = 0xFFFFU;
        rxArray[i].object = NULL;
        rxArray[i].CANrx_callback = NULL;
    }
    for (i = 0U; i < txSize; i++)
    {
        txArray[i].bufferFull = false;
    }
    return CO_ERROR_NO;
}

void CO_CANmodule_disable(CO_CANmodule_t *CANmodule)
{
    if (CANmodule != NULL)
    {
        CANmodule->CANnormal = false;
    }
}

CO_ReturnError_t CO_CANrxBufferInit(CO_CANmodule_t *CANmodule, uint16_t index, uint16_t ident, uint16_t mask,
                                    bool_t rtr, void *object, void (*CANrx_callback)(void *object, void *message))
{
    CO_CANrx_t *buffer;

    if ((CANmodule == NULL) || (object == NULL) || (CANrx_callback == NULL) || (index >= CANmodule->rxSize))
    {
        return CO_ERROR_ILLEGAL_ARGUMENT;
    }
    buffer = &CANmodule->rxArray[index];
    buffer->object = object;
    buffer->CANrx_callback = CANrx_callback;
    buffer->ident = (uint16_t)((ident & 0x07FFU) | (rtr ? 0x0800U : 0U));
    buffer->mask = (uint16_t)((mask & 0x07FFU) | 0x0800U);
    return CO_ERROR_NO;
}

CO_CANtx_t *CO_CANtxBufferInit(CO_CANmodule_t *CANmodule, uint16_t index, uint16_t ident, bool_t rtr,
                               uint8_t noOfBytes, bool_t syncFlag)
{
    CO_CANtx_t *buffer;

    if ((CANmodule == NULL) || (index >= CANmodule->txSize))
    {
        return NULL;
    }
    buffer = &CANmodule->txArray[index];
    buffer->ident = ((uint32_t)ident & 0x07FFU) | (rtr ? 0x8000U : 0U);
    buffer->DLC = noOfBytes;
    buffer->bufferFull = false;
    buffer->syncFlag = syncFlag;
    return buffer;
}

/* 向 CAN0 / CAN1 发送一帧：
 * 若某一路处于活跃状态（1 s 内有收发），必须等待其邮箱空闲才能认为发送成功；
 * 未接线 / 无应答的一路若邮箱满直接跳过，不阻塞活跃总线。 */
static bool co_driver_send(const CO_CANtx_t *buffer)
{
    const uint64_t now = micros64();
    const uint16_t id = (uint16_t)(buffer->ident & 0x07FFU);
    const uint8_t rtr = ((buffer->ident & 0x8000U) != 0U) ? 1U : 0U;
    const uint8_t dlc = (buffer->DLC > 8U) ? 8U : buffer->DLC;
    int alive0 = bsp_can_alive(0U, now);
    int alive1 = bsp_can_alive(1U, now);
    int ok = 1;
    int any_sent = 0;

    /* 活跃接口先检查邮箱，避免单路发了、另一路满导致重复发 */
    if ((alive0 && !bsp_can_tx_free(0U)) || (alive1 && !bsp_can_tx_free(1U)))
    {
        return false;
    }

    if (bsp_can_send_std(0U, id, rtr, buffer->data, dlc))
    {
        any_sent = 1;
    }
    else if (alive0)
    {
        ok = 0;
    }

    if (bsp_can_send_std(1U, id, rtr, buffer->data, dlc))
    {
        any_sent = 1;
    }
    else if (alive1)
    {
        ok = 0;
    }

    if (any_sent)
    {
        s_last_tx_us = now;
    }
    /* 两路都还没活跃时，只要成功放进至少一个邮箱（或都没空就返回 false 下次重试） */
    if (!alive0 && !alive1)
    {
        return any_sent != 0;
    }
    return ok != 0;
}

CO_ReturnError_t CO_CANsend(CO_CANmodule_t *CANmodule, CO_CANtx_t *buffer)
{
    CO_ReturnError_t err = CO_ERROR_NO;

    if (buffer->bufferFull)
    {
        if (!CANmodule->firstCANtxMessage)
        {
            CANmodule->CANerrorStatus |= CO_CAN_ERRTX_OVERFLOW;
        }
        err = CO_ERROR_TX_OVERFLOW;
    }
    if ((CANmodule->CANtxCount == 0U) && co_driver_send(buffer))
    {
        CANmodule->firstCANtxMessage = false;
        CANmodule->bufferInhibitFlag = buffer->syncFlag;
    }
    else if (!buffer->bufferFull)
    {
        buffer->bufferFull = true;
        CANmodule->CANtxCount++;
    }
    return err;
}

void co_driver_flush(CO_CANmodule_t *CANmodule)
{
    CO_CANtx_t *buffer = &CANmodule->txArray[0];
    uint16_t i;

    for (i = CANmodule->txSize; (i > 0U) && (CANmodule->CANtxCount > 0U); i--, buffer++)
    {
        if (buffer->bufferFull)
        {
            if (!co_driver_send(buffer))
            {
                break;
            }
            buffer->bufferFull = false;
            CANmodule->CANtxCount--;
            CANmodule->firstCANtxMessage = false;
        }
    }
}

void CO_CANclearPendingSyncPDOs(CO_CANmodule_t *CANmodule)
{
    uint32_t deleted = 0U;
    CO_CANtx_t *buffer = &CANmodule->txArray[0];
    uint16_t i;

    for (i = CANmodule->txSize; i > 0U; i--, buffer++)
    {
        if (buffer->bufferFull && buffer->syncFlag)
        {
            buffer->bufferFull = false;
            CANmodule->CANtxCount--;
            deleted++;
        }
    }
    if (deleted != 0U)
    {
        CANmodule->CANerrorStatus |= CO_CAN_ERRTX_PDO_LATE;
    }
}

void CO_CANmodule_process(CO_CANmodule_t *CANmodule)
{
    bsp_can_stats_t s0, s1;
    const uint64_t now = micros64();
    int a0 = bsp_can_alive(0U, now);
    int a1 = bsp_can_alive(1U, now);
    uint8_t tec, rec, bus_off;
    uint32_t overruns, err;

    bsp_can_stats(0U, &s0);
    bsp_can_stats(1U, &s1);

    /* 只统计活跃接口的错误；若两路都不活跃则取两者较小 TEC（避免未接的一路误报 bus warning） */
    if (a0 && a1)
    {
        tec = (s0.tec > s1.tec) ? s0.tec : s1.tec;
        rec = (s0.rec > s1.rec) ? s0.rec : s1.rec;
        bus_off = (s0.bus_off || s1.bus_off) ? 1U : 0U;
    }
    else if (a0)
    {
        tec = s0.tec;
        rec = s0.rec;
        bus_off = s0.bus_off;
    }
    else if (a1)
    {
        tec = s1.tec;
        rec = s1.rec;
        bus_off = s1.bus_off;
    }
    else
    {
        tec = (s0.tec < s1.tec) ? s0.tec : s1.tec;
        rec = (s0.rec < s1.rec) ? s0.rec : s1.rec;
        bus_off = (s0.bus_off && s1.bus_off) ? 1U : 0U;
    }
    overruns = s0.rx_overruns + s1.rx_overruns;
    err = ((uint32_t)bus_off << 24) | ((uint32_t)tec << 16) | ((uint32_t)rec << 8) | (overruns ? 1U : 0U);

    if (CANmodule->errOld != err)
    {
        uint16_t status = CANmodule->CANerrorStatus;
        CANmodule->errOld = err;
        if (bus_off)
        {
            status |= CO_CAN_ERRTX_BUS_OFF;
        }
        else
        {
            status &= (uint16_t)(0xFFFFU ^ (CO_CAN_ERRTX_BUS_OFF | CO_CAN_ERRRX_WARNING | CO_CAN_ERRRX_PASSIVE
                                            | CO_CAN_ERRTX_WARNING | CO_CAN_ERRTX_PASSIVE));
            if (rec >= 128U)
                status |= CO_CAN_ERRRX_WARNING | CO_CAN_ERRRX_PASSIVE;
            else if (rec >= 96U)
                status |= CO_CAN_ERRRX_WARNING;

            if (tec >= 128U)
                status |= CO_CAN_ERRTX_WARNING | CO_CAN_ERRTX_PASSIVE;
            else if (tec >= 96U)
                status |= CO_CAN_ERRTX_WARNING;

            if ((status & CO_CAN_ERRTX_PASSIVE) == 0U)
                status &= (uint16_t)(0xFFFFU ^ CO_CAN_ERRTX_OVERFLOW);
        }
        if (overruns != 0U)
            status |= CO_CAN_ERRRX_OVERFLOW;
        CANmodule->CANerrorStatus = status;
    }
}

void co_driver_receive(CO_CANmodule_t *CANmodule, uint16_t ident, bool_t rtr, uint8_t dlc, const uint8_t *data)
{
    CO_CANrxMsg_t msg;
    const uint16_t key = (uint16_t)((ident & 0x07FFU) | (rtr ? 0x0800U : 0U));
    CO_CANrx_t *buffer = &CANmodule->rxArray[0];
    uint16_t i;

    msg.ident = ident & 0x07FFU;
    msg.dlc = (dlc > 8U) ? 8U : dlc;
    if (msg.dlc > 0U && data != NULL)
    {
        memcpy(msg.data, data, msg.dlc);
    }
    for (i = CANmodule->rxSize; i > 0U; i--, buffer++)
    {
        if ((buffer->CANrx_callback != NULL) && (((key ^ buffer->ident) & buffer->mask) == 0U))
        {
            buffer->CANrx_callback(buffer->object, &msg);
            break;
        }
    }
}
