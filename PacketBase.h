#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>

// Base class for packet handling with length-prefixed protocol
class PacketBase {
public:
    // Serialize data with length prefix (4 bytes big-endian)
    static int SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize) {
        if (!data || dataLen < 0 || !buffer || bufferSize < 4 + dataLen) {
            return -1;
        }
        
        unsigned long netLength = htonl((unsigned long)dataLen);
        memcpy(buffer, &netLength, 4);
        
        if (dataLen > 0) {
            memcpy(buffer + 4, data, dataLen);
        }
        
        return 4 + dataLen;
    }
    
    // Overload for unsigned char*
    static int SerializePacket(const unsigned char* data, int dataLen, char* buffer, int bufferSize) {
        return SerializePacket((const char*)data, dataLen, buffer, bufferSize);
    }
    
    // Deserialize packet - extract payload from length-prefixed buffer
    static int DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen) {
        if (!buffer || bufferSize < 4 || !output || !outputLen) {
            return 0;
        }
        
        unsigned long netLength;
        memcpy(&netLength, buffer, 4);
        int payloadLength = (int)ntohl(netLength);
        
        if (payloadLength < 0 || payloadLength > 10000) {
            return -1;
        }
        
        if (bufferSize < 4 + payloadLength) {
            return 0;  // Incomplete packet
        }
        
        if (*outputLen < payloadLength) {
            *outputLen = payloadLength;
            return -1;  // Output buffer too small
        }
        
        memcpy(output, buffer + 4, payloadLength);
        *outputLen = payloadLength;
        
        return 4 + payloadLength;  // Return total bytes consumed
    }
    
    // Peek at packet length without deserializing
    static int PeekPacketLength(const char* buffer, int bufferSize) {
        if (!buffer || bufferSize < 4) {
            return -1;
        }
        
        unsigned long netLength;
        memcpy(&netLength, buffer, 4);
        return (int)ntohl(netLength);
    }
};





