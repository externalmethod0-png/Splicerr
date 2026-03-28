import { httpRequest } from "./native-bridge"

export async function fetch(input: string, init?: RequestInit) {
    return await httpRequest(input, init)
}
