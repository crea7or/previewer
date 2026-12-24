// TypeScript sample
import type { Request } from './http';

@Injectable()
export class UserService<T extends object> implements Service {
  private readonly users: Map<string, T> = new Map();

  async find(id: string | number): Promise<T | undefined> {
    const key = `user:${id}`;
    return this.users.get(key) as T;
  }
}

export type Mapped<T> = { readonly [K in keyof T]?: T[K] };
export enum Color { Red = 1, Green = 2 }
