#pragma once

#include <string>

namespace common {

// Mascara o PAN para log: 6 primeiros + '*' + 4 últimos (ex.: 435087******2776).
// Nunca devolve o valor original: entrada curta demais vira só asteriscos.
inline std::string mask_pan(const std::string& pan) {
    if (pan.length() < 10) {
        return std::string(pan.length(), '*');
    }
    return pan.substr(0, 6) + std::string(pan.length() - 10, '*') + pan.substr(pan.length() - 4);
}

// Mascara toda ocorrência do PAN dentro de um texto de log (ex.: dump hexadecimal de ISO 8583,
// onde o DE 2 em BCD aparece com os próprios dígitos).
inline std::string mask_pan_in(std::string text, const std::string& pan) {
    if (pan.length() < 10) {
        return text;
    }
    const std::string masked = mask_pan(pan);
    for (std::size_t pos = text.find(pan); pos != std::string::npos; pos = text.find(pan, pos + masked.length())) {
        text.replace(pos, pan.length(), masked);
    }
    return text;
}

} // namespace common
