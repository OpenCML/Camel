// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The words of an entry's `command`, split the way the shell that ran it split them: quotes group and
 * are removed, and a backslash outside single quotes takes the next character as it is. So
 * `-DNAME=\"text\"` reaches the compiler as `-DNAME="text"`, as it did in the build.
 */
export function shellWords(command) {
    const words = []
    let word = null
    let quote = null
    for (let index = 0; index < command.length; index += 1) {
        const char = command[index]
        if (quote === "'") {
            if (char === "'") quote = null
            else word += char
            continue
        }
        if (char === '\\' && index + 1 < command.length && (quote === null || '"\\$`'.includes(command[index + 1]))) {
            word = (word ?? '') + command[index + 1]
            index += 1
            continue
        }
        if (quote === '"') {
            if (char === '"') quote = null
            else word += char
            continue
        }
        if (char === '"' || char === "'") {
            quote = char
            word = word ?? ''
            continue
        }
        if (/\s/.test(char)) {
            if (word !== null) words.push(word)
            word = null
            continue
        }
        word = (word ?? '') + char
    }
    if (word !== null) words.push(word)
    return words
}
