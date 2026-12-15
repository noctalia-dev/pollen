import { defineParams } from '@sveltejs/kit/params';

export const params = defineParams({
  // A frozen docs release under /docs/<version>/, such as 0.3 or 1.0.2.
  version: (param) => /^\d+(\.\d+)+$/.test(param) ? param : undefined
});
