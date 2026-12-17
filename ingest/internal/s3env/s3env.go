// Package s3env builds the S3 client from the WINNOW_S3_* environment (ingest/README.md).
package s3env

import (
	"os"

	"github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"
)

// FromEnv returns the client, the bucket (default winnow-clips) and the endpoint.
func FromEnv() (*minio.Client, string, string, error) {
	endpoint := os.Getenv("WINNOW_S3_ENDPOINT")
	bucket := os.Getenv("WINNOW_S3_BUCKET")
	if bucket == "" {
		bucket = "winnow-clips"
	}
	c, err := minio.New(endpoint, &minio.Options{
		Creds:  credentials.NewStaticV4(os.Getenv("WINNOW_S3_ACCESS_KEY"), os.Getenv("WINNOW_S3_SECRET_KEY"), ""),
		Secure: os.Getenv("WINNOW_S3_SECURE") == "1",
		Region: os.Getenv("WINNOW_S3_REGION"),
	})
	return c, bucket, endpoint, err
}

// PublicFromEnv returns a client for presigning video URLs at WINNOW_S3_PUBLIC_ENDPOINT, the address
// a browser reaches the store at when it differs from the service's (make demo: the service sees
// s3:8333, the browser localhost:8334). Nil when unset. Presigning is offline: with the region given,
// the client never calls the public address itself.
func PublicFromEnv() (*minio.Client, error) {
	endpoint := os.Getenv("WINNOW_S3_PUBLIC_ENDPOINT")
	if endpoint == "" {
		return nil, nil
	}
	region := os.Getenv("WINNOW_S3_REGION")
	if region == "" {
		region = "us-east-1"
	}
	return minio.New(endpoint, &minio.Options{
		Creds:  credentials.NewStaticV4(os.Getenv("WINNOW_S3_ACCESS_KEY"), os.Getenv("WINNOW_S3_SECRET_KEY"), ""),
		Secure: os.Getenv("WINNOW_S3_PUBLIC_SECURE") == "1",
		Region: region,
	})
}
