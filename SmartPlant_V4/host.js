// EC2 static host; no simulated API or secrets exposed.
const express = require('express');
const app = express();
app.disable('x-powered-by');

// Serve only the public frontend directory.
app.use(express.static(__dirname + '/public'));

// Listen on the configured EC2 port; use a reverse proxy for HTTPS.
app.listen(Number(process.env.PORT || 3000), '0.0.0.0', () => console.log('SmartPlant website listening'));
