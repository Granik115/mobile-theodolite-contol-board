/*
 * ssi_encoder.cpp
 *
 *  Created on: Dec 26, 2024
 *      Author: mvm
 */

#include "ssi_encoder.h"
#include "sync/timer_channel.h"

SSIEncoder::SSIEncoder(uint32_t resolution, bool hasAlarmBit, uint32_t dataPinBBAddr, uint32_t clkDataBBAddr, bool grayCode)
{
  m_resolution = resolution;
  m_hasAlarm = hasAlarmBit;
  m_pinDataBBAddr = dataPinBBAddr;
  m_pinClkBBAddr = clkDataBBAddr;
  m_ssiBusState = SSIBusState_RESET;
  m_currentBit = 0;
  m_clkPinVal = 1;
  m_isAlarm = false;
  m_isGray = grayCode;
  m_encoderAngleRaw = 0;
  m_encoderTmpData = 0;
  m_encoderData = 0;
  m_update = false;
  WRITE_BB(m_pinClkBBAddr, m_clkPinVal);
}

bool SSIEncoder::isrHandler()
{
  if (!m_update)
    return false;

  switch (m_ssiBusState)
  {
    case SSIBusState_RESET:
      m_clkPinVal = 0;
      m_currentBit = 0;
      m_encoderTmpData = 0;
      WRITE_BB(m_pinClkBBAddr, m_clkPinVal);
      m_ssiBusState = SSIBusState_LATCH;
      break;
    case SSIBusState_LATCH:
      m_clkPinVal = 1;
      WRITE_BB(m_pinClkBBAddr, m_clkPinVal);
      m_ssiBusState = SSIBusState_RECEIVING;
      break;
    case SSIBusState_RECEIVING:
      if (m_clkPinVal == 0)
      {
        m_encoderTmpData = (m_encoderTmpData << 1) | READ_BB(m_pinDataBBAddr);
        m_currentBit++;
      }
      m_clkPinVal = !m_clkPinVal;
      WRITE_BB(m_pinClkBBAddr, m_clkPinVal);
      if (m_currentBit > m_resolution + (uint8_t)m_hasAlarm - 1)
      {
        m_currentBit = 0;
        uint32_t encoderData = m_encoderTmpData;
        bool isAlarm = false;
        if (m_hasAlarm)
        {
          const uint32_t alarmBitMask = 0x1 << m_resolution;
          isAlarm = !(encoderData & alarmBitMask);
          encoderData = encoderData & (~alarmBitMask);
        }
        m_isAlarm = isAlarm;

        // An SSI alarm means that the position bits in this frame are not valid.
        // Keep the last good code so other users of getEncoderCode() cannot observe
        // a synthetic jump. Sensor::update() will reject this sample via -1 below.
        if (!isAlarm)
        {
          m_encoderData = encoderData;
          if(m_isGray)
            m_encoderAngleRaw = grayDecode(m_encoderData);
          else
            m_encoderAngleRaw = m_encoderData;
        }
        m_ssiBusState = SSIBusState_RELEASING;
      }
      break;
    case SSIBusState_RELEASING:
      if (m_currentBit++ >= SSI_RESET_COUNT)
      {
        m_update = false;
        m_ssiBusState = SSIBusState_RESET;
      }
      break;
    default:
      break;
  }
  return m_update;
}

void SSIEncoder::update()
{
  // Do not restart a transfer which has not yet reached the release state.
  if (!m_update)
  {
    m_update = true;
    enableSSITimer();
  }
  Sensor::update();
}

uint32_t SSIEncoder::grayDecode(uint32_t data)
{
  uint32_t decoded = 0;
  for (decoded = 0; data; data >>= 1)
    decoded ^= data;
  return decoded;
}

int32_t SSIEncoder::getEncoderCode()
{
  return m_encoderAngleRaw;
}

float SSIEncoder::getSensorAngle()
{
  if (m_isAlarm)
    // SimpleFOC treats negative sensor angles as invalid and keeps its previous
    // angle/velocity state. Returning zero here used to create a real position
    // step whenever the encoder asserted its alarm bit for one SSI frame.
    return -1.0f;
  return (_2PI * m_encoderAngleRaw) / (1 << m_resolution);
}

int SSIEncoder::needsSearch()
{
  return 0;
}
