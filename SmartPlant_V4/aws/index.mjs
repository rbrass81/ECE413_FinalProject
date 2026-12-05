// API Gateway HTTP API v2 Lambda. Authentication and ownership are checked here,
// not merely in the browser. No secrets or device certificates in source.
import { DynamoDBClient } from '@aws-sdk/client-dynamodb';
import { DynamoDBDocumentClient, GetCommand, PutCommand, QueryCommand, DeleteCommand, ScanCommand } from '@aws-sdk/lib-dynamodb';
import { IoTDataPlaneClient, PublishCommand } from '@aws-sdk/client-iot-data-plane';
import bcrypt from 'bcryptjs';
import jwt from 'jwt-simple';
import { randomUUID, timingSafeEqual } from 'node:crypto';
// AWS SDK clients use the Lambda execution role; secrets are environment variables.
const db = DynamoDBDocumentClient.from(new DynamoDBClient({}));
const E = process.env;
const iot = new IoTDataPlaneClient({ endpoint: 'https://' + E.AWS_IOT_DATA_ENDPOINT });
// Standard API Gateway JSON response.
const response = (statusCode, body) => ({
    statusCode,
    headers: {
        'content-type': 'application/json',
        'cache-control': 'no-store'
    },
    body: JSON.stringify(body)
});
// Use consistent reads for account, ownership, and session checks.
const get = async (TableName, Key) => (await db.send(new GetCommand({
    TableName, Key, ConsistentRead: true
}))).Item;
// Conditional writes prevent duplicate accounts or competing device claims.
const put = (TableName, Item, condition) => db.send(new PutCommand({
    TableName,
    Item,
    ...(condition ? {
        ConditionExpression: 'attribute_not_exists(#key)',
        ExpressionAttributeNames: { '#key': condition }
    } : {})
}));
const pct = x => Number.isInteger(x) && x >= 0 && x <= 100;
const validNode = n => ['plant-01', 'plant-02'].includes(n);
// Compare private claim codes without a short-circuit byte comparison.
const secretEqual = (a, b) => typeof a === 'string' && typeof b === 'string' && a.length > 0 && Buffer.byteLength(a) === Buffer.byteLength(b) && timingSafeEqual(Buffer.from(a), Buffer.from(b));
// Verify the JWT signature, expiration, and active server-side session.
async function auth(event) {
    try {
        const token = (event.headers?.authorization || event.headers?.Authorization || '').replace(/^Bearer /, '');
        const claims = jwt.decode(token, E.JWT_SECRET, false, 'HS256');
        if (!claims.exp || claims.exp <= Date.now() / 1000)
            return null;
        const session = await get(E.SESSIONS_TABLE, { jti: claims.jti });
        return session && session.email === claims.email && session.expires > Date.now() / 1000 ? claims : null;
    }
    catch {
        return null;
    }
}
// Entry point for all seven HTTP API routes.
export async function handler(event) {
    try {
        if (!E.JWT_SECRET || E.JWT_SECRET.length < 32)
            throw Error('JWT_SECRET missing');
        const method = event.requestContext.http.method, path = event.rawPath;
        let b;
        try {
            b = JSON.parse(event.body || '{}');
            if (!b || typeof b !== 'object' || Array.isArray(b))
                throw Error();
        }
        catch {
            return response(400, { error: 'Invalid JSON' });
        }
        // Normalize email addresses consistently before account lookup.
        const email = typeof b.email === 'string' ? b.email.trim().toLowerCase() : '';
        if (method === 'POST' && ['/auth/register', '/auth/login'].includes(path)) {
            if (!/^\S+@\S+\.\S+$/.test(email) || typeof b.password !== 'string' || b.password.length < 8 || Buffer.byteLength(b.password) > 72)
                return response(400, { error: 'Valid email and password of 8–72 bytes required' });
            // Store a salted bcrypt password hash, never the plaintext password.
            if (path.endsWith('register')) {
                try {
                    await put(E.USERS_TABLE, { email, passwordHash: await bcrypt.hash(b.password, 10) }, 'email');
                }
                catch (e) {
                    if (e.name === 'ConditionalCheckFailedException')
                        return response(409, { error: 'Account already exists' });
                    throw e;
                }
                return response(201, { ok: true });
            }
            const u = await get(E.USERS_TABLE, { email });
            if (!u || !await bcrypt.compare(b.password, u.passwordHash))
                return response(401, { error: 'Invalid credentials' });
            // Issue a one-hour signed token tied to a revocable session.
            const jti = randomUUID(), exp = Math.floor(Date.now() / 1000) + 3600;
            await put(E.SESSIONS_TABLE, {
                jti, email, expires: exp
            });
            return response(200, { token: jwt.encode({
                    email, jti, exp
                }, E.JWT_SECRET, 'HS256') });
        }
        // Every route below this point requires authentication.
        const user = await auth(event);
        if (!user)
            return response(401, { error: 'Please log in' });
        if (method === 'POST' && path === '/auth/logout') {
            await db.send(new DeleteCommand({ TableName: E.SESSIONS_TABLE, Key: { jti: user.jti } }));
            return response(200, { ok: true });
        }
        if (path === '/devices' && method === 'GET') {
            const devices = [];
            for (const node of ['plant-01', 'plant-02']) {
                const d = await get(E.DEVICES_TABLE, { node });
                if (d?.owner === user.email)
                    devices.push({ deviceId: node, name: node === 'plant-01' ? 'Pot 1' : 'Pot 2' });
            }
            return response(200, { devices });
        }
        // Claim a device only with its private code and prevent ownership takeover.
        if (path === '/devices' && method === 'POST') {
            const node = b.deviceId;
            if (!validNode(node))
                return response(404, { error: 'Unknown node' });
            if (!secretEqual(b.claimCode, E[node === 'plant-01' ? 'CLAIM_CODE_01' : 'CLAIM_CODE_02']))
                return response(403, { error: 'Invalid claim code' });
            try {
                await put(E.DEVICES_TABLE, { node, owner: user.email }, 'node');
            }
            catch (e) {
                if (e.name === 'ConditionalCheckFailedException') {
                    const d = await get(E.DEVICES_TABLE, { node });
                    if (d?.owner !== user.email)
                        return response(409, { error: 'Already claimed' });
                }
                else
                    throw e;
            }
            return response(200, { ok: true });
        }
        // Verify ownership before accessing readings or sending commands.
        const match = path.match(/^\/(readings|commands)\/([^/]+)$/);
        if (!match)
            return response(404, { error: 'Unknown route' });
        const node = decodeURIComponent(match[2]);
        if (!validNode(node) || (await get(E.DEVICES_TABLE, { node }))?.owner !== user.email)
            return response(403, { error: 'Device not registered to account' });
        // Query newest readings first using the node partition and timestamp sort key.
        const query = limit => db.send(new QueryCommand({
            TableName: E.TABLE_NAME,
            KeyConditionExpression: '#n = :n',
            ExpressionAttributeNames: { '#n': 'node' },
            ExpressionAttributeValues: { ':n': node },
            ScanIndexForward: false,
            Limit: limit,
            ConsistentRead: true
        }));
        if (match[1] === 'readings' && method === 'GET') {
            const r = await query(60);
            return response(200, { node, readings: r.Items || [] });
        }
        if (match[1] === 'commands' && method === 'POST') {
            let command;
            // Whitelist command types and validate their parameters.
            switch (b.type) {
                case 'setMode':
                    if (['auto', 'manual'].includes(b.mode))
                        command = { type: b.type, mode: b.mode };
                    break;
                case 'setThreshold':
                    if (pct(b.threshold))
                        command = { type: b.type, threshold: b.threshold };
                    break;
                case 'water':
                    if (b.durationSec === 3)
                        command = { type: b.type, durationSec: 3 };
                    break;
                case 'stop':
                    command = { type: b.type };
                    break;
            }
            if (!command)
                return response(400, { error: 'Invalid command' });
            // Use the latest report to reject unsafe or stale control requests.
            const latest = (await query(1)).Items?.[0];
            if (command.type !== 'stop' && (!latest || Date.now() - latest.recorded_at > 30000))
                return response(409, { error: 'No recent device report' });
            if ((command.type === 'setThreshold' || (command.type === 'setMode' && command.mode === 'auto')) && (!Number.isInteger(latest?.dry_raw) || !Number.isInteger(latest?.wet_raw) || latest.dry_raw < 0 || latest.dry_raw > 4095 || latest.wet_raw < 0 || latest.wet_raw > 4095 || latest.dry_raw === latest.wet_raw))
                return response(409, { error: 'Valid device calibration required' });
            if (command.type === 'water' && (latest.mode !== 'manual' || latest.pump_on !== false))
                return response(409, { error: 'Manual mode and idle pump required' });
            // Publish only to the selected node; expiry and ID support firmware safeguards.
            const commandId = randomUUID();
            await iot.send(new PublishCommand({
                topic: `smartplant/${node}/command`,
                qos: 1,
                retain: false,
                payload: Buffer.from(JSON.stringify({
                    node,
                    ...command,
                    command_id: commandId,
                    expires_at: Date.now() + 10000
                }))
            }));
            return response(202, { commandId, message: 'Command published; awaiting node report' });
        }
        return response(405, { error: 'Method not allowed' });
    }
    catch (e) {
        console.error(e.name, e.message);
        return response(500, { error: 'Backend request failed' });
    }
}
